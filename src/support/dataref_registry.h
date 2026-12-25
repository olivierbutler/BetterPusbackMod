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
 * Copyright 2025 Saso Kiselkov. All rights reserved.
 */
/**
 * \file
 * This file contains automation machinery to help bulk dataref and command
 * destruction on plugin unload time. This avoids leaving dangling datarefs
 * and commands around and promotes code cleanliness. ("DCR" = Dataref and
 * Command Registration)
 *
 * The automation works using two functions. On plugin startup, you should
 * first call dcr_init() before attempting to use any other function or
 * macro in this file. Then use any of the `DCR_CREATE_*` family of macros,
 * or `dcr_*_cmd` functions to create/register datarefs and commands. The
 * DCR machinery will keep track of any datarefs and commands you've
 * created and/or registered. On plugin shutdown, you must call dcr_fini()
 * after you are done with any dataref manipulations. This will proceed
 * to delete and unregister any previously registered datarefs and
 * commands using any of the DCR family of macros and functions. Thus, you
 * won't need to keep track of making sure to clean up after each dataref.
 * You can simply create datarefs and commands without worrying about
 * immediately writing cleanup routines for all of them.
 * @see dcr_init(), dcr_fini()
 * @see DCR_CREATE_I(), DCR_CREATE_F(), DCR_CREATE_F64(), etc.
 * @see dcr_find_cmd(), dcr_create_cmd(), etc.
 */

#ifndef	BP_SUPPORT_DATAREF_REGISTRY_H
#define	BP_SUPPORT_DATAREF_REGISTRY_H

#include <stdarg.h>
#include <stdbool.h>

#include "dataref.h"
#define dcr_init bp_support_dcr_init
#define dcr_fini bp_support_dcr_fini
#define dcr_alloc_rdr bp_support_dcr_alloc_rdr
#define dcr_get_dr bp_support_dcr_get_dr
#define dcr_insert_rdr bp_support_dcr_insert_rdr

#ifdef	__cplusplus
extern "C" {
#endif

API_EXPORT void dcr_init(void);
API_EXPORT void dcr_fini(void);

API_EXPORT void *dcr_alloc_rdr(void);
API_EXPORT dr_t *dcr_get_dr(void *token);
API_EXPORT void dcr_insert_rdr(void *token);
#ifdef	__clang
#pragma	GCC	diagnostic	push
#pragma	GCC	diagnostic	ignored "-Wnull-dereference"
#endif

/**
 * Internal, do not call, use the type-specific `DCR_CREATE` macros instead,
 * such as DCR_CREATE_I() or DCR_CREATE_F().
 */
#define	DCR_CREATE_COMMON(type, dr_ptr, ...) \
	do { \
		void *__rdr = dcr_alloc_rdr(); \
		dr_t *__dr = dcr_get_dr(__rdr); \
		dr_create_ ## type ## _cfg(__dr, __VA_ARGS__); \
		dcr_insert_rdr(__rdr); \
		dr_t **bp_dcr_output = (dr_t **)(dr_ptr); \
		if (bp_dcr_output != NULL) \
			*bp_dcr_output = __dr; \
	} while (0)
#define	DCR_CREATE_F(dr_p, __value, __writable, ...)		\
	DCR_CREATE_COMMON(f, dr_p, __value, \
	    (dr_cfg_t){ .writable = (__writable) }, __VA_ARGS__)
#define	DCR_CREATE_F_CFG(dr_p, __value, __cfg, ...)		\
	DCR_CREATE_COMMON(f, dr_p, __value, __cfg, __VA_ARGS__)
/**
 * Same as DCR_CREATE_I(), except creates a dataref using dr_create_f64().
 */
#define	DCR_CREATE_VI(dr_p, __value, __n, __writable, ...)	\
	DCR_CREATE_COMMON(vi, dr_p, __value, \
	    (dr_cfg_t){ .writable = (__writable), .count = (__n) }, __VA_ARGS__)
#define	DCR_CREATE_VI_CFG(dr_p, __value, __cfg, ...)	\
	DCR_CREATE_COMMON(vi, dr_p, __value, __cfg, __VA_ARGS__)
/**
 * Same as DCR_CREATE_VI(), except creates an array dataref using
 * dr_create_vf().
 */
#ifdef	__clang
#pragma	GCC	diagnostic	pop
#endif

#ifdef	__cplusplus
}
#endif

#endif	/* BP_SUPPORT_DATAREF_REGISTRY_H */

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
