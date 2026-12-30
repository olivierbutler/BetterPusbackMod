#include <GL/glew.h>
#include <AL/al.h>
#include <AL/alc.h>
#include <opusfile.h>
#include <ogg/ogg.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include <png.h>
#include <zlib.h>
#include <pcre2.h>
#include <libxml/parser.h>
#include <curl/curl.h>
#include <openssl/ssl.h>
#include <cglm/cglm.h>
#include <cglm/version.h>
#include <XPLMUtilities.h>
#include <XPWidgets.h>
#if defined(__MINGW32__)
#include <thread>
#ifndef _GLIBCXX_HAS_GTHREADS
#include <mingw.thread.h>
#else
#error The reviewed MinGW toolchain uses the win32 thread fallback
#endif
#include <FF_A320/SharedValue.h>
#endif

static_assert(sizeof(void *) == 8, "64-bit dependency ABI");
static_assert(CGLM_VERSION_MAJOR == 0 && CGLM_VERSION_MINOR == 7 && CGLM_VERSION_PATCH == 9, "cglm");
static_assert(FREETYPE_MAJOR == 2 && FREETYPE_MINOR == 8 && FREETYPE_PATCH == 1, "FreeType");
static_assert(PNG_LIBPNG_VER == 10640, "libpng");
static_assert(ZLIB_VERNUM == 0x1310, "zlib");
static_assert(PCRE2_MAJOR == 10 && PCRE2_MINOR == 42, "PCRE2");
static_assert(LIBXML_VERSION == 20914, "libxml2");
static_assert(LIBCURL_VERSION_NUM == 0x080d00, "curl");
static_assert(OPENSSL_VERSION_MAJOR == 3 && OPENSSL_VERSION_MINOR == 5 && OPENSSL_VERSION_PATCH == 0, "OpenSSL");

template <typename T> static void require_symbol(T symbol)
{
    T volatile address = symbol;
    (void)address;
}

#if defined(__MINGW32__)
static void thread_probe()
{
    std::thread worker([] {});
    worker.join();
}
#endif

// LINK ONLY. Keep references without calling SDK, audio or graphics APIs.
int main()
{
    require_symbol(&glewContextInit);
    require_symbol(&alcOpenDevice);
    require_symbol(&alcCloseDevice);
    require_symbol(&op_open_memory);
    require_symbol(&op_free);
    require_symbol(&opus_get_version_string);
    require_symbol(&ogg_sync_init);
    require_symbol(&FT_Init_FreeType);
    require_symbol(&FT_Done_FreeType);
    require_symbol(&png_create_read_struct);
    require_symbol(&png_read_info);
    require_symbol(&zlibVersion);
    require_symbol(&pcre2_compile);
    require_symbol(&xmlReadMemory);
    require_symbol(&curl_easy_init);
    require_symbol(&curl_easy_perform);
    require_symbol(&SSL_CTX_new);
    require_symbol(&SSL_connect);
    require_symbol(&OPENSSL_init_crypto);
    vec3 v = {1, 2, 3};
#if APL || IBM
    require_symbol(&XPLMGetVersions);
    require_symbol(&XPIsWidgetVisible);
#endif
#if defined(__MINGW32__)
    require_symbol(&thread_probe);
#endif
    return glm_vec3_norm(v) > 0 ? 0 : 1;
}
