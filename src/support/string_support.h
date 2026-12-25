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

#ifndef BP_SUPPORT_STRINGS_H
#define BP_SUPPORT_STRINGS_H
#include "base.h"
#ifdef __cplusplus
extern "C" {
#endif
#define strsplit bp_support_strsplit
char ** strsplit(const char *input, const char *sep, bool_t skip_empty, size_t *num);
#define free_strlist bp_support_free_strlist
void free_strlist(char **comps, size_t num);
#define append_format bp_support_append_format
void append_format(char **str, size_t *sz, const char *format, ...);
#define unescape_percent bp_support_unescape_percent
void unescape_percent(char *str);
#define strtolower bp_support_strtolower
void strtolower(char *str);
#define strtoupper bp_support_strtoupper
void strtoupper(char *str);
#define lacf_strlcpy bp_support_lacf_strlcpy
void lacf_strlcpy(char *restrict dest, const char *restrict src, size_t cap);
#if IBM || LIN
#define strlcpy lacf_strlcpy
#endif
static inline char *
vsprintf_alloc(const char *fmt, va_list ap)
{
	va_list ap2;
	int l;
	char *str;

	ASSERT(fmt != NULL);

	va_copy(ap2, ap);
	l = vsnprintf(NULL, 0, fmt, ap2);
	va_end(ap2);

	ASSERT(l >= 0);
	str = (char *)safe_malloc(l + 1);
	(void)vsnprintf(str, l + 1, fmt, ap);

	return (str);
}

PRINTF_ATTR(1) static inline char *
sprintf_alloc(const char *fmt, ...)
{
	va_list ap;
	char *str;

	ASSERT(fmt != NULL);

	va_start(ap, fmt);
	str = vsprintf_alloc(fmt, ap);
	va_end(ap);

	return (str);
}

#ifdef __cplusplus
}
#endif
#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
