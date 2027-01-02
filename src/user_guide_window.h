/*
 * CDDL HEADER START
 *
 * This file and its contents are supplied under the terms of the
 * Common Development and Distribution License ("CDDL"), version 1.0.
 * You may only use this file in accordance with the terms of version
 * 1.0 of the CDDL.
 *
 * A full copy of the text of the CDDL should have accompanied this
 * source.  A copy of the text of the CDDL is also available via the
 * Internet at http://www.illumos.org/license/CDDL.
 *
 * CDDL HEADER END
 */

#ifndef _USER_GUIDE_WINDOW_H_
#define _USER_GUIDE_WINDOW_H_

#include <XPLMMenus.h>
#include <acfutils/types.h>

#ifdef __cplusplus
extern "C" {
#endif

void bp_user_guide_toggle(void);
void bp_user_guide_open(void);
void bp_user_guide_open_anchor(const char *anchor);
void bp_user_guide_fini(void);
bool_t bp_user_guide_is_visible(void);
void bp_user_guide_set_menu(XPLMMenuID menu, int item_idx);

#ifdef __cplusplus
}
#endif

#endif /* _USER_GUIDE_WINDOW_H_ */
