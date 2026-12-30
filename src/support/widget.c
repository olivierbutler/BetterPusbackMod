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

#include "widget.h"
#include <XPLMDisplay.h>

XPWidgetID
create_widget_rel(int x, int y, bool_t y_from_bottom, int width, int height,
    int visible, const char *descr, int root, XPWidgetID container,
    XPWidgetClass cls)
{
	return (create_widget_rel2(x, y, y_from_bottom, width, height, visible,
	    descr, root, container, container, cls));
}

XPWidgetID
create_widget_rel2(int x, int y, bool_t y_from_bottom, int width, int height,
    int visible, const char *descr, int root, XPWidgetID container,
    XPWidgetID coord_ref, XPWidgetClass cls)
{
	int wleft = 0, wtop = 0, wright = 0, wbottom = 0;
	int bottom, right;

	if (container != NULL) {
		XPGetWidgetGeometry(coord_ref, &wleft, &wtop, &wright,
		    &wbottom);
	} else {
		XPLMGetScreenSize(&wright, &wtop);
		if (!y_from_bottom && y + height > wtop)
			y = wtop - height;
		else if (y_from_bottom && y - height < 0)
			y = height;
		if (x + width > wright)
			x = wright - width;
	}

	x += wleft;
	if (!y_from_bottom) {
		y = wtop - y;
		bottom = y - height;
	} else {
		y = wbottom + y;
		bottom = y - height;
	}
	right = x + width;

	return (XPCreateWidget(x, y, right, bottom, visible, descr, root,
	    container, cls));
}

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
