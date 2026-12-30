#include "../src/support/glew.h"
#include <assert.h>
#include <stdio.h>
#if !IBM
#include <pthread.h>
#endif

static GLEWContext *main_context;
static void check_context(void)
{
    GLEWContext *ctx = glewGetContext();
    assert(ctx && ctx != main_context && glewGetContext() == ctx);
    ctx->__GLEW_VERSION_1_1 = GL_TRUE;
}
#if IBM
static DWORD WINAPI worker(LPVOID unused)
{
    (void)unused;
    check_context();
    bp_support_glew_dllmain_hook(DLL_THREAD_DETACH);
    return 0;
}
#else
static void *worker(void *unused)
{
    (void)unused;
    check_context();
    return NULL;
}
#endif
static void silent(const char *msg) { (void)msg; }
int main(void)
{
    log_init(silent, "test");
#if IBM
    bp_support_glew_dllmain_hook(DLL_PROCESS_ATTACH);
#endif
    main_context = glewGetContext();
    assert(main_context && glewGetContext() == main_context);
    main_context->__GLEW_VERSION_1_1 = GL_FALSE;
#if IBM
    HANDLE thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    assert(thread && WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0);
    CloseHandle(thread);
#else
    pthread_t thread;
    assert(pthread_create(&thread, NULL, worker, NULL) == 0);
    assert(pthread_join(thread, NULL) == 0);
#endif
    assert(!main_context->__GLEW_VERSION_1_1);
#if IBM
    bp_support_glew_dllmain_hook(DLL_PROCESS_DETACH);
    bp_support_glew_dllmain_hook(DLL_PROCESS_ATTACH);
    assert(glewGetContext());
    bp_support_glew_dllmain_hook(DLL_PROCESS_DETACH);
#endif
    log_fini();
    puts("GLEW per-thread context passed");
    return 0;
}
