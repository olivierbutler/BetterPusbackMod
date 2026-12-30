/*
 * Derived from libacfutils (CDDL-1.0), Copyright 2019 Saso Kiselkov.
 * See COPYING for the license.
 */
#ifndef BP_SUPPORT_GLEW_H
#define BP_SUPPORT_GLEW_H
#ifndef GLEW_MX
#define GLEW_MX
#endif
#ifndef GLEW_STATIC
#define GLEW_STATIC
#endif
#include <GL/glew.h>
#include "base.h"
#ifdef __cplusplus
extern "C" {
#endif
GLEWContext *bp_support_glew_get_context(void);
static inline GLEWContext *
glewGetContext(void)
{
    return bp_support_glew_get_context();
}
#if IBM
void bp_support_glew_dllmain_hook(DWORD reason);
#define lacf_glew_dllmain_hook(reason) bp_support_glew_dllmain_hook(reason)
#else
#define lacf_glew_dllmain_hook(reason) ((void)(reason))
#endif
#ifdef __cplusplus
}
#endif
#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
