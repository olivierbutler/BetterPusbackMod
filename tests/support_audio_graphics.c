#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <alc.h>
#include <alext.h>
#include <XPWidgets.h>
#include <XPLMDisplay.h>
#if BP_SUPPORT_ORACLE
#include <acfutils/wav.h>
#include <acfutils/log.h>
XPWidgetID create_widget_rel(int, int, bool_t, int, int, int,
    const char *, int, XPWidgetID, XPWidgetClass);
XPWidgetID create_widget_rel2(int, int, bool_t, int, int, int,
    const char *, int, XPWidgetID, XPWidgetID, XPWidgetClass);
#else
#include "../src/support/audio.h"
#include "../src/support/widget.h"
#endif

struct ALCdevice { int id; };
struct ALCcontext { ALCdevice *device; int id; };
static ALCdevice devices[8];
static ALCcontext contexts[8];
static ALCcontext *current, *thread_context;
static unsigned nd, nc, next_id;
static unsigned live_buffers, live_sources;
static ALenum pending_error;
static int fail_upload;
static int fail_switch, fail_restore;

/* MinGW retains exported oracle functions even when this fixture does not
 * exercise them. Unexpected SDK calls still fail instead of being ignored. */
void alGetSourcef(ALuint s, ALenum p, ALfloat *v)
{ (void)s; (void)p; (void)v; assert(0); }
void alSource3f(ALuint s, ALenum p, ALfloat x, ALfloat y, ALfloat z)
{ (void)s; (void)p; (void)x; (void)y; (void)z; assert(0); }
void alDistanceModel(ALenum model)
{ (void)model; assert(0); }
void alListener3f(ALenum p, ALfloat x, ALfloat y, ALfloat z)
{ (void)p; (void)x; (void)y; (void)z; assert(0); }
void alGetListener3f(ALenum p, ALfloat *x, ALfloat *y, ALfloat *z)
{ (void)p; (void)x; (void)y; (void)z; assert(0); }
void alListenerfv(ALenum p, const ALfloat *v)
{ (void)p; (void)v; assert(0); }

const ALCchar *alcGetString(ALCdevice *dev, ALCenum param)
{
    assert(!dev && param == ALC_ALL_DEVICES_SPECIFIER);
    return "Device A\0Device B\0";
}
ALCdevice *alcOpenDevice(const ALCchar *name)
{
    printf("open %s\n", name ? name : "default");
    if (name && strcmp(name, "missing") == 0) return NULL;
    assert(nd < 8);
    devices[nd].id = (int)nd + 1;
    return &devices[nd++];
}
ALCcontext *alcCreateContext(ALCdevice *dev, const ALCint *attrs)
{
    assert(dev && nc < 8);
    contexts[nc] = (ALCcontext){dev, (int)nc + 1};
    printf("create %d %d\n", dev->id, attrs != NULL);
    return &contexts[nc++];
}
ALCenum alcGetError(ALCdevice *dev) { (void)dev; return ALC_NO_ERROR; }
ALCcontext *alcGetCurrentContext(void) { return current; }
ALCdevice *alcGetContextsDevice(ALCcontext *ctx) { return ctx->device; }
ALCboolean alcMakeContextCurrent(ALCcontext *ctx)
{
    if (ctx && fail_switch) {
        --fail_switch;
        return ALC_FALSE;
    }
    if (!ctx && current && fail_restore) {
        --fail_restore;
        return ALC_FALSE;
    }
    current = ctx;
    return ALC_TRUE;
}
ALCboolean alcSetThreadContext(ALCcontext *ctx)
{
    thread_context = ctx;
    printf("thread context %d\n", ctx ? ctx->id : 0);
    return ALC_TRUE;
}
void alcDestroyContext(ALCcontext *ctx)
{
    printf("destroy %d\n", ctx->id);
    assert(ctx != current && ctx != thread_context);
}
ALCboolean alcCloseDevice(ALCdevice *dev)
{
    printf("close %d\n", dev->id);
    return ALC_TRUE;
}
ALenum alGetError(void) {
    ALenum error = pending_error;
    pending_error = AL_NO_ERROR;
    return error;
}
static int context_id(void)
{
    ALCcontext *ctx = thread_context ? thread_context : current;
    assert(ctx);
    return ctx->id;
}
void alGenBuffers(ALsizei n, ALuint *b)
{
    assert(n == 1); *b = ++next_id; ++live_buffers;
}
void alDeleteBuffers(ALsizei n, const ALuint *b)
{
    assert(n == 1 && *b && live_buffers); --live_buffers;
}
void alGenSources(ALsizei n, ALuint *s)
{
    assert(n == 1); *s = ++next_id; ++live_sources;
}
void alDeleteSources(ALsizei n, const ALuint *s)
{
    assert(n == 1 && *s && live_sources); --live_sources;
}
void alBufferData(ALuint b, ALenum format, const ALvoid *buf,
    ALsizei bytes, ALsizei rate)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    assert(b && buf && bytes > 0 && rate > 0);
    for (ALsizei i = 0; i < bytes; ++i) {
        hash ^= ((const uint8_t *)buf)[i]; hash *= UINT64_C(1099511628211);
    }
    printf("pcm %d %d %d %d %016llx\n", context_id(), format, bytes, rate,
        (unsigned long long)hash);
    if (fail_upload)
        pending_error = AL_INVALID_VALUE;
}
void alSourcei(ALuint s, ALenum p, ALint v)
{ printf("i %d %u %d %d\n", context_id(), s, p, v); }
void alSourcef(ALuint s, ALenum p, ALfloat v)
{ printf("f %d %u %d %a\n", context_id(), s, p, (double)v); }
void alSourcefv(ALuint s, ALenum p, const ALfloat *v)
{ printf("fv %d %u %d %a %a %a\n", context_id(), s, p,
    (double)v[0], (double)v[1], (double)v[2]); }
void alSourcePlay(ALuint s) { printf("play %d %u\n", context_id(), s); }
void alSourceStop(ALuint s) { printf("stop %d %u\n", context_id(), s); }

void XPLMGetScreenSize(int *w, int *h) { *w = 800; *h = 600; }
void XPGetWidgetGeometry(XPWidgetID wid, int *l, int *t, int *r, int *b)
{
    assert(wid);
    *l = 50; *t = 500; *r = 400; *b = 100;
}
XPWidgetID XPCreateWidget(int l, int t, int r, int b, int visible,
    const char *desc, int root, XPWidgetID container, XPWidgetClass cls)
{
    printf("widget %d %d %d %d %d %s %d %d %d\n", l,t,r,b,visible,desc,
        root, container != NULL, (int)cls);
    return (XPWidgetID)(uintptr_t)1;
}
static void silent(const char *s) { (void)s; }

int main(int argc, char **argv)
{
    log_init(silent, "test");
#if !BP_SUPPORT_ORACLE
    if (argc == 3 && strcmp(argv[1], "--failure-path") == 0) {
        alc_t *isolated = openal_init(NULL, B_FALSE);
        assert(isolated && !current);
        fail_switch = 1;
        assert(!wav_load(argv[2], "switch failure", isolated));
        assert(!current && !live_buffers && !live_sources);
        fail_restore = 1;
        assert(!wav_load(argv[2], "restore failure", isolated));
        assert(!current && !live_buffers && !live_sources);
        fail_upload = 1;
        assert(!wav_load(argv[2], "failure", isolated));
        assert(!current && !live_buffers && !live_sources);
        fail_upload = 0;
        wav_t *wav = wav_load(argv[2], "success", isolated);
        assert(wav && !current);
        wav_free(wav);
        assert(!current && !live_buffers && !live_sources);
        openal_fini(isolated);
        log_fini();
        return 0;
    }
    if (argc == 3 && strcmp(argv[1], "--incompatible-links") == 0) {
        alc_t *isolated = openal_init(NULL, B_FALSE);
        assert(isolated && !wav_load(argv[2], "chained", isolated));
        assert(!current && !live_buffers && !live_sources);
        openal_fini(isolated);
        log_fini();
        return 0;
    }
#endif
    size_t num = 0;
    char **names = openal_list_output_devs(&num);
    assert(num == 2);
    for (size_t i = 0; i < num; ++i) {
        puts(names[i]); free(names[i]);
    }
    free(names);
    assert(!openal_init("missing", B_FALSE));
    alc_t *shared = openal_init(NULL, B_TRUE);
    assert(shared && current);
    ALCcontext *host = current;
    alc_t *private = openal_init("Device B", B_FALSE);
    alc_t *shared2 = openal_init("Device A", B_TRUE);
    alc_t *local = openal_init2("Device A", B_FALSE, NULL, B_TRUE);
    assert(private && shared2 && local && current == host);
    openal_fini(local);
    for (int i = 1; i < argc; ++i) {
        printf("asset %d\n", i);
        wav_t *wav = wav_load(argv[i], "asset", i % 2 ? private : shared2);
        assert(wav && wav->duration > 0);
        printf("duration %a %u %u %u\n", wav->duration,
            wav->fmt.n_channels, wav->fmt.srate, wav->fmt.bps);
        wav_set_gain(wav, 0.7f);
        wav_set_pitch(wav, 1.2f);
        wav_set_loop(wav, B_TRUE);
        assert(wav_play(wav));
        wav_stop(wav);
        wav_free(wav);
        assert(current == host && !live_sources && !live_buffers);
    }
    assert(!wav_play(NULL));
    wav_stop(NULL);
    wav_set_gain(NULL, 1);
    wav_set_pitch(NULL, 1);
    wav_set_loop(NULL, B_TRUE);
    openal_fini(private);
    openal_fini(shared2);
    openal_fini(shared);
    assert(current == host);
    for (int bottom = 0; bottom < 2; ++bottom)
        for (int container = 0; container < 2; ++container)
            for (int i = 0; i < 4; ++i)
                create_widget_rel(i * 300, i * 250, bottom, 150, 100,
                    1, "test", 0, (XPWidgetID)(uintptr_t)container, 1);
    create_widget_rel2(10,20,0,100,30,1,"relative",0,
        (XPWidgetID)(uintptr_t)1,(XPWidgetID)(uintptr_t)2,1);
    log_fini();
    return 0;
}
