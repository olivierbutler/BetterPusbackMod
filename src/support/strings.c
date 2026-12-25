/*
 * CDDL HEADER START
 *
 * The contents of this file are subject to the terms of the
 * Common Development and Distribution License, Version 1.0 only
 * (the "License").  You may not use this file except in compliance
 * with the License.
 *
 * You can obtain a copy of the license in the file COPYING
 * or http://www.opensource.org/licenses/CDDL-1.0.
 * See the License for the specific language governing permissions
 * and limitations under the License.
 *
 * When distributing Covered Code, include this CDDL HEADER in each
 * file and include the License file COPYING.
 * If applicable, add the following below this CDDL HEADER, with the
 * fields enclosed by brackets "[]" replaced with your own identifying
 * information: Portions Copyright [yyyy] [name of copyright owner]
 *
 * CDDL HEADER END
 */
/*
 * Copyright 2023 Saso Kiselkov. All rights reserved.
 */

#include "string_support.h"
char **
strsplit(const char *input, const char *sep, bool_t skip_empty, size_t *num)
{
	ASSERT(input != NULL);
	ASSERT(sep != NULL);
	ASSERT(num != NULL);

	char **result;
	size_t i = 0, n = 0;
	size_t seplen = strlen(sep);

	for (const char *a = input, *b = strstr(a, sep);
	    a != NULL; a = b + seplen, b = strstr(a, sep)) {
		if (b == NULL) {
			b = input + strlen(input);
			if (a != b || !skip_empty)
				n++;
			break;
		}
		if (a == b && skip_empty)
			continue;
		n++;
	}
	// IMPORTANT: make sure we always return at least 1 element!
	// Even if no separators were found, an empty line still counts
	// as a single element.
	if (n == 0) {
		*num = 1;
		result = safe_malloc(sizeof (char *));
		result[0] = safe_calloc(1, sizeof (char));
		return (result);
	}

	result = safe_calloc(n, sizeof (char *));

	for (const char *a = input, *b = strstr(a, sep);
	    a != NULL; a = b + seplen, b = strstr(a, sep)) {
		if (b == NULL) {
			b = input + strlen(input);
			if (a != b || !skip_empty) {
				result[i] = safe_calloc(b - a + 1,
				    sizeof (char));
				memcpy(result[i], a, b - a);
			}
			break;
		}
		if (a == b && skip_empty)
			continue;
		ASSERT(i < n);
		result[i] = safe_calloc(b - a + 1, sizeof (char));
		memcpy(result[i], a, b - a);
		i++;
	}
	*num = n;

	return (result);
}

void
free_strlist(char **comps, size_t num)
{
	if (comps == NULL)
		return;
	for (size_t i = 0; i < num; i++)
		free(comps[i]);
	free(comps);
}

void
append_format(char **str, size_t *sz, const char *format, ...)
{
	va_list ap;
	int needed;

	va_start(ap, format);
	needed = vsnprintf(NULL, 0, format, ap);
	va_end(ap);

	va_start(ap, format);
	*str = safe_realloc(*str, *sz + needed + 1);
	(void) vsnprintf(*str + *sz, needed + 1, format, ap);
	*sz += needed;
	va_end(ap);
}

void
unescape_percent(char *str)
{
	for (int i = 0, n = strlen(str); i + 2 < n; i++) {
		/* Skip non-parseable hex digits */
		if (str[i] == '%' && isxdigit(str[i + 1]) &&
		    isxdigit(str[i + 2])) {
			char dig[3] = { str[i + 1], str[i + 2], 0 };
			unsigned val;
			sscanf(dig, "%x", &val);
			str[i] = val;
			memmove(&str[i + 1], &str[i + 3], (n - i) - 2);
			n -= 2;
		}
	}
}

API_EXPORT void
strtolower(char *str)
{
	for (int i = 0, n = strlen(str); i < n; i++)
		str[i] = tolower(str[i]);
}

API_EXPORT void
strtoupper(char *str)
{
	for (int i = 0, n = strlen(str); i < n; i++)
		str[i] = toupper(str[i]);
}

void
lacf_strlcpy(char *restrict dest, const char *restrict src, size_t cap)
{
	size_t l;

	ASSERT(cap != 0);
	/*
	 * We MUSTN'T use strlen here, because src may be SIGNIFICANTLY
	 * larger than dest and we don't want to measure the ENTIRE body
	 * of src. We only care for length UP TO the destination capacity.
	 */
	for (l = 0; l + 1 < cap && src[l] != '\0'; l++)
		;
	/*
	 * Due to a bug in GCC, we can't use strncpy, as it sometimes throws
	 * "call to __builtin___strncpy_chk will always overflow destination
	 * buffer", even when it's absolutely NOT the case.
	 */
	memcpy(dest, src, MIN(cap - 1, l + 1));
	/* Insure the string is ALWAYS terminated */
	dest[cap - 1] = '\0';
}

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
