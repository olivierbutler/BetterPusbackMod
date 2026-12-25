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

#ifndef BP_SUPPORT_WIDGET_H
#define BP_SUPPORT_WIDGET_H
#include "base.h"
#include <XPWidgets.h>
#ifdef __cplusplus
extern "C" {
#endif
#define create_widget_rel bp_support_create_widget_rel
#define create_widget_rel2 bp_support_create_widget_rel2

XPWidgetID create_widget_rel(int x, int y, bool_t y_from_bottom, int width,
    int height, int visible, const char *descr, int root,
    XPWidgetID container, XPWidgetClass cls);
XPWidgetID create_widget_rel2(int x, int y, bool_t y_from_bottom, int width,
    int height, int visible, const char *descr, int root,
    XPWidgetID container, XPWidgetID coord_ref, XPWidgetClass cls);
#ifdef __cplusplus
}
#endif
#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
