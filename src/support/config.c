/*
 * CDDL HEADER START
 *
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the CDDL is also available via the Internet at
 * http://www.illumos.org/license/CDDL.
 *
 * CDDL HEADER END
 */
/*
 * Copyright 2023 Saso Kiselkov. All rights reserved.
 */

#include <ctype.h>
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include <curl/curl.h>

#include "avl.h"
#include "base64.h"
#include "config.h"
#include "string_support.h"
#include "parser.h"

struct conf {
	avl_tree_t	tree;
};

typedef enum {
	CONF_KEY_STR,
	CONF_KEY_DATA
} conf_key_type_t;

typedef struct {
	char			*key;
	conf_key_type_t		type;
	union {
		char		*str;
		struct {
			void	*buf;
			size_t	sz;
		} data;
	};
	avl_node_t	node;
} conf_key_t;

static void conf_set_common(conf_t *conf, const char *key,
    const char *fmt, ...) PRINTF_ATTR(3);

static int
conf_key_compar(const void *a, const void *b)
{
	const conf_key_t *ka = a, *kb = b;
	int c = strcmp(ka->key, kb->key);
	if (c < 0)
		return (-1);
	else if (c == 0)
		return (0);
	else
		return (1);
}

conf_t *
conf_create_empty(void)
{
	conf_t *conf = safe_calloc(1, sizeof (*conf));
	avl_create(&conf->tree, conf_key_compar, sizeof (conf_key_t),
	    offsetof(conf_key_t, node));
	return (conf);
}

void
conf_free(conf_t *conf)
{
	void *cookie = NULL;
	conf_key_t *ck;

	while ((ck = avl_destroy_nodes(&conf->tree, &cookie)) != NULL) {
		free(ck->key);
		switch (ck->type) {
		case CONF_KEY_STR:
			free(ck->str);
			break;
		case CONF_KEY_DATA:
			free(ck->data.buf);
			break;
		default:
			VERIFY(0);
		}
		free(ck);
	}
	avl_destroy(&conf->tree);
	free(conf);
}

static inline void
ck_free_value(conf_key_t *ck)
{
	ASSERT(ck != NULL);
	switch (ck->type) {
	case CONF_KEY_STR:
		free(ck->str);
		ck->str = NULL;
		break;
	case CONF_KEY_DATA:
		free(ck->data.buf);
		memset(&ck->data, 0, sizeof (ck->data));
		break;
	default:
		VERIFY(0);
	}
}

static bool_t
conf_parse_line(char *line, conf_t *conf)
{
	char *sep;
	conf_key_t srch;
	conf_key_t *ck;
	avl_index_t where;
	conf_key_type_t type;
	bool unescape = false;

	ASSERT(line != NULL);
	ASSERT(conf != NULL);

	sep = strstr(line, "`");
	if (sep != NULL) {
		type = CONF_KEY_DATA;
		sep[0] = '\0';
	} else {
		sep = strstr(line, "%=");
		if (sep != NULL) {
			type = CONF_KEY_STR;
			sep[0] = '\0';
			sep++;
			sep[0] = '\0';
			unescape = true;
		} else {
			sep = strstr(line, "=");
			if (sep != NULL) {
				sep[0] = '\0';
				type = CONF_KEY_STR;
			} else {
				return (B_FALSE);
			}
		}
	}
	strip_space(line);
	strip_space(&sep[1]);

	srch.key = safe_malloc(strlen(line) + 1);
	srch.type = type;
	strcpy(srch.key, line);
	strtolower(srch.key);	/* keys are case-insensitive */
	ck = avl_find(&conf->tree, &srch, &where);
	if (ck == NULL) {
		/* if the key didn't exist yet, create a new one */
		ck = safe_calloc(1, sizeof (*ck));
		ck->key = srch.key;
		avl_insert(&conf->tree, ck, where);
	} else {
		/* key already exists, free the search one */
		free(srch.key);
	}
	ck_free_value(ck);
	ck->type = type;
	if (type == CONF_KEY_STR) {
		ck->str = safe_malloc(strlen(&sep[1]) + 1);
		strcpy(ck->str, &sep[1]);
		if (unescape)
			unescape_percent(ck->str);
	} else {
		size_t l = strlen(&sep[1]);
		ssize_t sz_est = BASE64_DEC_SIZE(l);
		ssize_t sz_dec;
		ck->data.buf = safe_malloc(sz_est);
		sz_dec = lacf_base64_decode((const uint8_t *)&sep[1],
		    l, ck->data.buf);
		if (sz_dec <= 0)
			return (B_FALSE);
		ck->data.sz = sz_dec;
	}
	return (B_TRUE);
}

conf_t *
conf_read(FILE *fp, int *errline)
{
	conf_t *conf;
	char *line = NULL;
	size_t linecap = 0;
	unsigned linenum = 0;

	ASSERT(fp != NULL);
	conf = conf_create_empty();
	while (!feof(fp)) {
		if (parser_get_next_file_line(fp, &line, &linecap,
		    &linenum) <= 0)
			break;
		if (!conf_parse_line(line, conf))
			goto errout;
	}
	free(line);
	return (conf);
errout:
	free(line);
	conf_free(conf);
	if (errline != NULL)
		*errline = linenum;
	return (NULL);
}

static bool_t
needs_escape(const char *str)
{
	ASSERT(str != NULL);

	for (unsigned i = 0, n = strlen(str); i < n; i++) {
		if ((i == 0 && isspace(str[i])) ||
		    (i + 1 == n && isspace(str[i]))) {
			/* String begins and ends in whitespace */
			return (true);
		}
		if (str[i] < 32 || str[i] == '#' || str[i] == '%' ||
		    str[i] == '`') {
			/* String contains chars that could confuse us */
			return (true);
		}
	}
	return (false);
}

bool_t
conf_write(const conf_t *conf, FILE *fp)
{
	char *data_buf = NULL;
	size_t cap = 0;
	ASSERT(fp != NULL);
	CURL *curl = curl_easy_init();
	ASSERT(curl != NULL);
	ASSERT(conf != NULL);

	if (fprintf(fp, "# libacfutils configuration file - "
	    "DO NOT EDIT!\n") < 0)
		goto errout;

	for (conf_key_t *ck = avl_first(&conf->tree); ck != NULL;
	    ck = AVL_NEXT(&conf->tree, ck)) {
		switch (ck->type) {
		case CONF_KEY_STR:
			if (!needs_escape(ck->str)) {
				if (fprintf(fp, "%s = %s\n", ck->key,
				    ck->str) < 0)
					goto errout;
			} else {
				char *str = curl_easy_escape(curl, ck->str, 0);
				int result = fprintf(fp, "%s %%= %s\n",
				    ck->key, str);
				curl_free(str);
				if (result < 0)
					goto errout;
			}
			break;
		case CONF_KEY_DATA: {
			size_t req = BASE64_ENC_SIZE(ck->data.sz);
			size_t act;
			if (req > cap) {
				free(data_buf);
				cap = req;
				data_buf = safe_malloc(cap + 1);
			}
			act = lacf_base64_encode(ck->data.buf, ck->data.sz,
			    (uint8_t *)data_buf);
			data_buf[act] = '\0';
			fprintf(fp, "%s`%s\n", ck->key, data_buf);
			break;
		}
		default:
			VERIFY(0);
		}
	}
	free(data_buf);
	curl_easy_cleanup(curl);
	return (B_TRUE);
errout:
	free(data_buf);
	curl_easy_cleanup(curl);
	return (B_FALSE);
}

static conf_key_t *
conf_find(const conf_t *conf, const char *key, avl_index_t *where)
{
	char *buf = safe_strdup(key);
	strtolower(buf);
	const conf_key_t srch = { .key = buf };
	conf_key_t *result = avl_find(&conf->tree, &srch, where);
	free(buf);
	return (result);
}

bool_t
conf_get_str(const conf_t *conf, const char *key, const char **value)
{
	const conf_key_t *ck;

	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	ASSERT(value != NULL);
	ck = conf_find(conf, key, NULL);
	if (ck == NULL || ck->type != CONF_KEY_STR)
		return (B_FALSE);
	*value = ck->str;
	return (B_TRUE);
}

bool_t
conf_get_i(const conf_t *conf, const char *key, int *value)
{
	const conf_key_t *ck;

	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	ASSERT(value != NULL);
	ck = conf_find(conf, key, NULL);
	if (ck == NULL || ck->type != CONF_KEY_STR)
		return (B_FALSE);
	*value = atoi(ck->str);
	return (B_TRUE);
}

bool_t
conf_get_d(const conf_t *conf, const char *key, double *value)
{
	const conf_key_t *ck;

	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	ASSERT(value != NULL);
	ck = conf_find(conf, key, NULL);
	if (ck == NULL || ck->type != CONF_KEY_STR)
		return (B_FALSE);
	if (strcmp(ck->str, "nan") == 0) {
		*value = NAN;
		return (true);
	} else {
		return (sscanf(ck->str, "%lf", value) == 1);
	}
}

bool_t
conf_get_f(const conf_t *conf, const char *key, float *value)
{
	const conf_key_t *ck;

	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	ASSERT(value != NULL);
	ck = conf_find(conf, key, NULL);
	if (ck == NULL || ck->type != CONF_KEY_STR)
		return (B_FALSE);
	if (strcmp(ck->str, "nan") == 0) {
		*value = NAN;
		return (true);
	} else {
		return (sscanf(ck->str, "%f", value) == 1);
	}
}

bool_t
conf_get_b(const conf_t *conf, const char *key, bool_t *value)
{
	const conf_key_t *ck;

	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	ASSERT(value != NULL);
	ck = conf_find(conf, key, NULL);
	if (ck == NULL || ck->type != CONF_KEY_STR)
		return (B_FALSE);
	*value = (strcmp(ck->str, "true") == 0 ||
	    strcmp(ck->str, "1") == 0 ||
	    strcmp(ck->str, "yes") == 0);
	return (B_TRUE);
}

void
conf_set_str(conf_t *conf, const char *key, const char *value)
{
	conf_key_t *ck;
	avl_index_t where;

	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	ck = conf_find(conf, key, &where);
	if (ck == NULL) {
		if (value == NULL)
			return;
		ck = safe_calloc(1, sizeof (*ck));
		ck->key = safe_strdup(key);
		strtolower(ck->key);
		avl_insert(&conf->tree, ck, where);
	}
	ck_free_value(ck);
	if (value == NULL) {
		avl_remove(&conf->tree, ck);
		free(ck->key);
		free(ck);
		return;
	} else {
		ck->type = CONF_KEY_STR;
		ck->str = safe_strdup(value);
	}
}

static void
conf_set_common(conf_t *conf, const char *key, const char *fmt, ...)
{
	int n;
	avl_index_t where;
	conf_key_t *ck = conf_find(conf, key, &where);
	va_list ap1, ap2;

	va_start(ap1, fmt);
	va_copy(ap2, ap1);

	if (ck == NULL) {
		ck = safe_calloc(1, sizeof (*ck));
		ck->key = safe_strdup(key);
		strtolower(ck->key);
		avl_insert(&conf->tree, ck, where);
	} else {
		ck_free_value(ck);
	}
	ck->type = CONF_KEY_STR;
	n = vsnprintf(NULL, 0, fmt, ap1);
	ASSERT3S(n, >, 0);
	ck->str = safe_malloc(n + 1);
	(void) vsnprintf(ck->str, n + 1, fmt, ap2);
	va_end(ap1);
	va_end(ap2);
}

void
conf_set_i(conf_t *conf, const char *key, int value)
{
	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	conf_set_common(conf, key, "%i", value);
}

void
conf_set_d(conf_t *conf, const char *key, double value)
{
	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	if (isnan(value))
		conf_set_str(conf, key, "nan");
	else
		conf_set_common(conf, key, "%.15f", value);
}

void
conf_set_f(conf_t *conf, const char *key, float value)
{
	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	if (isnan(value))
		conf_set_str(conf, key, "nan");
	else
		conf_set_common(conf, key, "%.12f", value);
}

void
conf_set_b(conf_t *conf, const char *key, bool_t value)
{
	ASSERT(conf != NULL);
	ASSERT(key != NULL);
	conf_set_common(conf, key, "%s", value ? "true" : "false");
}

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
