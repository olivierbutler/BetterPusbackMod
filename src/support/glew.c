/*
 * Derived from libacfutils (CDDL-1.0), Copyright 2019 Saso Kiselkov.
 * See COPYING for the license.
 */
#include "glew.h"

#if LIN
static _Thread_local GLEWContext context;
GLEWContext *
bp_support_glew_get_context(void)
{
    return &context;
}
#elif APL
#include <pthread.h>
static pthread_key_t key;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static void
make_key(void)
{
    VERIFY3S(pthread_key_create(&key, free), ==, 0);
}
GLEWContext *
bp_support_glew_get_context(void)
{
    VERIFY3S(pthread_once(&once, make_key), ==, 0);
    GLEWContext *ctx = pthread_getspecific(key);
    if (!ctx) {
        ctx = safe_malloc(sizeof (*ctx));
        VERIFY3S(pthread_setspecific(key, ctx), ==, 0);
    }
    return ctx;
}
#elif IBM
static DWORD key = TLS_OUT_OF_INDEXES;
GLEWContext *
bp_support_glew_get_context(void)
{
    VERIFY(key != TLS_OUT_OF_INDEXES);
    GLEWContext *ctx = TlsGetValue(key);
    if (!ctx) {
        ctx = safe_malloc(sizeof (*ctx));
        VERIFY(TlsSetValue(key, ctx));
    }
    return ctx;
}
void
bp_support_glew_dllmain_hook(DWORD reason)
{
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        VERIFY(key == TLS_OUT_OF_INDEXES);
        key = TlsAlloc();
        VERIFY(key != TLS_OUT_OF_INDEXES);
        break;
    case DLL_THREAD_DETACH:
    case DLL_PROCESS_DETACH:
        if (key != TLS_OUT_OF_INDEXES) {
            free(TlsGetValue(key));
            TlsSetValue(key, NULL);
            if (reason == DLL_PROCESS_DETACH) {
                TlsFree(key);
                key = TLS_OUT_OF_INDEXES;
            }
        }
        break;
    }
}
#else
#error Unsupported GLEW platform
#endif

/* BPB P1-P5 support adaptations by wahltho (2026); see support/README.md. */
