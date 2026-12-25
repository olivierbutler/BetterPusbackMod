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
 * Copyright 2019 Saso Kiselkov. All rights reserved.
 */

#include <stdbool.h>
#include <stddef.h>

#include "avl.h"
#include "dataref_registry.h"

static bool inited = false;
static avl_tree_t drs;

typedef struct {
	dr_t				dr;
	avl_node_t			node;
} reg_dr_t;

static int
reg_dr_compar(const void *a, const void *b)
{
	const reg_dr_t *ra = a, *rb = b;
	int res = strcmp(ra->dr.name, rb->dr.name);

	if (res < 0)
		return (-1);
	if (res > 0)
		return (1);
	return (0);
}


/**
 * Initializes the DCR machinery. This should be called before any of
 * the other DCR macros or functions are called - typically near the
 * top of your `XPluginEnable` or `XPluginStart` callbacks.
 */
void
dcr_init(void)
{
	ASSERT(!inited);
	inited = true;

	avl_create(&drs, reg_dr_compar, sizeof (reg_dr_t),
	    offsetof(reg_dr_t, node));
}

/**
 * Deinitializes the DCR machinery. This should be called on plugin shutdown
 * and after you are done with all dataref manipulations, typically near the
 * bottom of your `XPluginEnable` or `XPluginStart` callbacks.
 *
 * This function will go through all aggregated datarefs and commands that
 * were created using the DCR family of macros and functions and
 * destroy/unregister them all as necessary.
 */
void
dcr_fini(void)
{
	reg_dr_t *rdr;
	void *cookie;

	if (!inited)
		return;
	inited = B_FALSE;

	cookie = NULL;
	while ((rdr = avl_destroy_nodes(&drs, &cookie)) != NULL) {
		dr_delete(&rdr->dr);
		free(rdr);
	}
	avl_destroy(&drs);
}

/** Internal, do not call, use the `DCR_CREATE` macros instead */
void *
dcr_alloc_rdr(void)
{
	ASSERT(inited);
	return (safe_calloc(1, sizeof (reg_dr_t)));
}

/** Internal, do not call, use the `DCR_CREATE` macros instead */
dr_t *
dcr_get_dr(void *token)
{
	ASSERT(inited);
	ASSERT(token != NULL);
	return (&((reg_dr_t *)token)->dr);
}

/** Internal, do not call, use the `DCR_CREATE` macros instead */
void
dcr_insert_rdr(void *token)
{
	reg_dr_t *rdr;
	avl_index_t where;

	ASSERT(inited);
	ASSERT(token != NULL);
	rdr = token;
	ASSERT(rdr->dr.dr != NULL);

	VERIFY_MSG(avl_find(&drs, rdr, &where) == NULL,
	    "Duplicate dataref registration for dr %s\n", rdr->dr.name);
	avl_insert(&drs, rdr, where);
}

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
