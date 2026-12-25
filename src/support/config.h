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

#ifndef BP_SUPPORT_CONFIG_H
#define BP_SUPPORT_CONFIG_H
#include "base.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct conf conf_t;
#define conf_create_empty bp_support_conf_create_empty
#define conf_free bp_support_conf_free
#define conf_read bp_support_conf_read
#define conf_write bp_support_conf_write
#define conf_get_str bp_support_conf_get_str
#define conf_get_i bp_support_conf_get_i
#define conf_get_d bp_support_conf_get_d
#define conf_get_f bp_support_conf_get_f
#define conf_get_b bp_support_conf_get_b
#define conf_set_str bp_support_conf_set_str
#define conf_set_i bp_support_conf_set_i
#define conf_set_d bp_support_conf_set_d
#define conf_set_f bp_support_conf_set_f
#define conf_set_b bp_support_conf_set_b
API_EXPORT conf_t *conf_create_empty(void);
API_EXPORT void conf_free(conf_t *conf);
API_EXPORT conf_t *conf_read(FILE *fp, int *errline);
API_EXPORT bool_t conf_write(const conf_t *conf, FILE *fp);
API_EXPORT bool_t conf_get_str(const conf_t *conf, const char *key,
    const char **value);
API_EXPORT bool_t conf_get_i(const conf_t *conf, const char *key,
    int *value);
API_EXPORT bool_t conf_get_f(const conf_t *conf, const char *key,
    float *value);
API_EXPORT bool_t conf_get_d(const conf_t *conf, const char *key,
    double *value);
API_EXPORT bool_t conf_get_b(const conf_t *conf, const char *key,
    bool_t *value);
API_EXPORT void conf_set_str(conf_t *conf, const char *key, const char *value);
API_EXPORT void conf_set_i(conf_t *conf, const char *key, int value);
API_EXPORT void conf_set_f(conf_t *conf, const char *key, float value);
API_EXPORT void conf_set_d(conf_t *conf, const char *key, double value);
API_EXPORT void conf_set_b(conf_t *conf, const char *key, bool_t value);
#ifdef __cplusplus
}
#endif
#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
