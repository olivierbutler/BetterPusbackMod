# P4 source and build provenance

## Locked sources and versions

`manifest` separately hashes every copied installed header/archive and every
source/patch input. The acquisition origin of these exact bytes is the local
reference checkout `2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413`, not a fresh
upstream download. The source tarballs, patches and GLEW descriptor overlays
are copied under `.bpb-deps/sources/` with their relative paths intact.
The upstream projects below identify source families; independently fetched
upstream archive hashes/signatures are not claimed. Source content hashes
and binary content hashes are intentionally different kinds of evidence.

| Component | Version | Source under `sources/` | License evidence in source | Patch provenance |
| --- | --- | --- | --- | --- |
| [OpenAL Soft](https://openal-soft.org/) | 1.21.0 | `openal-soft/openal-soft-1.21.0.tar.bz2` | LGPL-2.0-or-later, `COPYING` | `cxx_standard.patch` Linux; `mingw_stdthreads.patch` Win; Win CMake edits below |
| [Opusfile](https://opus-codec.org/) | 0.7 | `opus/opusfile-0.7.tar.bz2` | BSD-3-Clause, `COPYING` | `opusfile.patch` |
| Opus | 1.2.1 | `opus/opus-1.2.1.tar.bz2` | BSD-3-Clause, `COPYING` | none |
| [Ogg](https://xiph.org/ogg/) | 1.3.2 | `opus/libogg-1.3.2.tar.bz2` | BSD-3-Clause, `COPYING` | none |
| [FreeType](https://freetype.org/) | 2.8.1 | `freetype/freetype-2.8.1.tar.bz2` | FTL or GPL-2.0, `docs/{LICENSE,FTL,GPLv2}.TXT` | none in static build |
| [libpng](http://www.libpng.org/pub/png/libpng.html) | 1.6.40 | `libpng/libpng-1.6.40.tar.bz2` | `LICENSE` (libpng license) | `libpng-mac-math.patch` all platforms |
| [PCRE2](https://www.pcre.org/) | 10.42 | `pcre2/pcre2-10.42.tar.bz2` | BSD-style, `COPYING` | none |
| [libxml2](https://gitlab.gnome.org/GNOME/libxml2) | 2.9.14 | `libxml2/libxml2-2.9.14.tar.bz2` | MIT, `Copyright` / `COPYING` | none |
| [curl](https://curl.se/) | 8.13.0 | `curl/curl-8.13.0.tar.bz2` | curl license, `COPYING` | none |
| [OpenSSL](https://www.openssl.org/) | 3.5.0 | `ssl/openssl-3.5.0.tar.bz2` | Apache-2.0, `LICENSE.txt` | `atexit.patch` |
| [zlib](https://zlib.net/) | 1.3.1 | `zlib/zlib-1.3.1.tar.gz` | zlib license, `LICENSE` | none |
| [GLEW](https://glew.sourceforge.net/) MX with GL 4.6 overlay | 1.13.0 | `glew/glew-1.13.0.tar.bz2` | BSD/MIT/Khronos notices, `LICENSE.txt` | `auto/` descriptors, `opengl_4.6.patch`, `cmdline_flags.patch`; `ld.patch` Linux/Win or `ctx_funcs_1.patch`, `ctx_funcs_2.patch` Mac |
| [cglm](https://github.com/recp/cglm) | 0.7.9 | `cglm/cglm-0.7.9.tar.bz2` | MIT, `LICENSE` | none; header-only |
| [X-Plane SDK](https://developer.x-plane.com/sdk/) | 4.1.1 (2024-10-10) | `sdk/4.1.1/` exact existing extracted files | `license.txt` | none; P0 digest `5f0aa29b94ff173e56ca93aec1070f8ab962e268717bbeaaf25360d867682c2a` |
| [mingw-std-threads](https://github.com/meganz/mingw-std-threads) | Git submodule pin `6c2061b7da41d6aa1b2162ff4383ec3ece864bc6` recorded in reference tree | `headers/mingw-std-threads/` pinned headers, CMake generator | BSD-2-Clause, `LICENSE` | no new changes |
| FF A320 SharedValue | reference-tree pin, no version field | `headers/FF_A320/SharedValue.h` | no explicit license in header | provenance/license clearance outstanding |

The SDK ZIP itself is not present in the reference; this is a byte-for-byte
pin of its extracted C development inputs, not an independently authenticated
SDK archive. OpenAL 1.19.1, the alternate visibility patch, FreeType DLL
export patch and GLEW DLL patch are not part of this static build recipe.
Read license files in locked tarballs; no distribution or license clearance
is implied. In particular retain OpenAL complete corresponding source and
patches, and qualify static LGPL relinking obligations before release. BPB
support RIFF/minimp3, fonts, ImGui, other product source/asset notices and
MP3 correction are separate owner/gate items, not artifacts of this bootstrap.

## Toolchain lock

Verified existing amd64 image: `sha256:75864ad8e87647a428ad15ad9d4727ff985882af5a4667f5b15038952c6f7b84`.
Ubuntu 22.04.5, GCC 11.4.0, MinGW GCC 10-win32 (package
`10.3.0-14ubuntu1+24.3`), binutils MinGW `2.38-3ubuntu1+9build1`,
CMake 3.22.1. `toolchain-packages.tsv` records the full installed package
versions directly from this image. `-dM -E -x c++` after including `<mutex>`
does not define `_GLIBCXX_HAS_GTHREADS` with the selected MinGW compiler.
Pin the existing image ID for repeatable compilation; `mingw-x64.cmake`
selects the cross compiler explicitly. The original image contained Qt and
qmake, but the new dependencies do not use them. The original base recipe
was Ubuntu 22.04 plus build-essential, cmake, zip, gettext, git, Mesa GL,
qt5-qmake/qtbase5-dev, mingw-w64/gcc/g++-mingw-w64, libz-mingw-w64-dev,
pkg-config, ALSA, PortAudio, PulseAudio, libsoundio, X11/Xcursor development
packages. A fresh apt resolution against today's mirror is **not** the locked
image; retaining/exporting that image or obtaining its historical apt/base
snapshot is still needed for a fully replayable image construction.

Native Mac toolchain observed: Xcode 27.3 (27C47), AppleClang 21.0.0,
target arm64-apple-darwin27.2.0, CMake 4.1.2. Use explicit
`DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer`. The reference
autoconf recipe requested minimum 10.9 universal (arm64 effective minimum
can be higher); OpenSSL requested 11.0, Curl/OpenAL CMake requested 10.13,
GLEW per-slice 10.9. These are configuration inputs, not a guarantee of
the deployed macOS minimum. Product minimum/ABI differences remain a gate.

## Source reconstruction recipe (OpenSSL executed in P5; other owners pending)

The independently replayable, byte-identical route is `build_deps.sh
bootstrap --seed ...`. For source reconstruction use a **new** scratch
directory under the external prefix, with its own install roots. Never
overwrite the locked baseline. Verify the source inputs first. No legacy
dependency build script or source tree is required. The options below are
transcribed from the active reference `build_*` scripts and checked against
available `config.log`, CMake caches and `.pc` files. Except for the separate
P5 OpenSSL rebuild, they are a candidate source recipe, not a claim that
archived binaries were reproduced from it.

Set `S` to the verified prefix's `sources`, `H` to its `headers`, `R` to a
fresh absolute scratch install root, and `P` to target platform. Extract
each indicated tarball into its own fresh source directory. Use `patch -p1`
from that extracted directory with the corresponding locked patch. Build
and install in separate directories (`R/<owner>`), then normalize selected
archives/headers to the prefix layout in README. Do not copy `.pc` files
into a runtime/consumer prefix. During this source build, use only its own
generated `.pc` files for explicit dependencies.

**Autoconf common profile**: `--prefix="$R/<owner>" --enable-static
--disable-shared`, `CFLAGS='-fvisibility=hidden -O2'`, analogous CXXFLAGS,
`LDFLAGS='-fvisibility=hidden'`; Linux append `-fPIC -m64` to flags;
MinGW add `--host=x86_64-w64-mingw32` and use the explicit compiler/binutils;
Mac append `-mmacosx-version-min=10.9 -arch x86_64 -arch arm64` to all
three flags (reference sometimes also passes 10.6 earlier). Run `make -jN`
then `make install`. Configure flags and dependency order:

| Owner | Additional options / input |
| --- | --- |
| zlib (first) | `./configure --static --64 --prefix="$R/zlib"` (not generic autoconf); set `CC=x86_64-w64-mingw32-gcc` on Win |
| png | `libpng-mac-math.patch`; add zlib `-I`/`-L` to flags; on Mac `--disable-hardware-optimizations --disable-arm-neon`; reference used `ARCH=x86_64` |
| freetype | `PKG_CONFIG_LIBDIR="$R/zlib/lib/pkgconfig"`, `--with-zlib=yes --with-bzip2=no --with-png=no --with-harfbuzz=no --with-old-mac-fonts=no --with-fsspec=no --with-fsref=no --with-quickdraw-toolbox=no --with-quickdraw-carbon=no --with-ats=no` |
| opus | `--disable-extra-programs --with-pic --disable-silent-rules`, `-DOPUS_EXPORT=`; Mac `--disable-intrinsics` |
| ogg | `--with-pic --disable-silent-rules` |
| opusfile | `opusfile.patch`; `--disable-http --disable-doc --with-pic --disable-silent-rules`; explicit `DEPS_CFLAGS="-I$R/opus/include/opus -I$R/ogg/include"`, `DEPS_LIBS="$R/opus/lib/libopus.a $R/ogg/lib/libogg.a"` |
| pcre2 | `-DPCRE2_STATIC` |
| xml2 | `--enable-silent-rules --with-pic --without-lzma --without-zlib --without-iconv --without-python --without-modules --without-http --without-ftp` |
| cglm | copy only verified tar's `include/cglm` |

**OpenSSL before curl:** patch `ssl/atexit.patch`, configure from a fresh
source tree using `./Configure no-shared no-dso no-tests no-docs
--prefix=/__bpb_static_tls__ --openssldir=/__bpb_static_tls__/ssl
--libdir=lib -fvisibility=hidden` plus platform
arguments: `-fPIC linux-x86_64`; `--cross-compile-prefix=x86_64-w64-mingw32-
mingw64`; or `-mmacosx-version-min=11.0 darwin64-x86_64-cc` and a separate
fresh tree/install for `darwin64-arm64-cc`. `make -jN build_libs`, then
`make DESTDIR="$R/openssl-stage" install_dev`. Copy only installed headers
and static archives under the logical prefix in the staging tree, never
install the logical prefix on the runtime host. Keep automatic configuration
loading enabled so explicit `OPENSSL_CONF` takes precedence. The absent
logical runtime directory is intentional; a missing default config is tolerated.
Mac: merge both libssl and libcrypto with `lipo -create`
into their final archive names in a fresh install directory. Compare
generated headers for both slices (the reference `configuration.h` files
compare equal); preserve all potentially architecture-specific defines.
The explicit `--libdir=lib` replaces the reference Linux/Win lib64 alias.
The P5 build uses only the locked OpenSSL tarball and `atexit.patch`, with
unchanged headers and feature profile. Curl remains the original P4 archive:
its inherited source-path literal is diagnostic, not a runtime dependency.
Full source reproducibility and Curl/OpenAL diagnostic-path cleanup are P6.
See [tls/README.md](tls/README.md) for the exact executed recipe, offline
invocations, provenance, assembly and qualification evidence.

**Curl:** CMake `-DCMAKE_POSITION_INDEPENDENT_CODE=ON -DBUILD_SHARED_LIBS=OFF
-DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DHTTP_ONLY=ON
-DENABLE_UNIX_SOCKETS=OFF -DCURL_DISABLE_COOKIES=ON -DCURL_DISABLE_NTLM=ON
-DCURL_WINDOWS_SSPI=OFF -DUSE_LIBIDN2=OFF -DUSE_WIN32_IDN=OFF
-DCURL_USE_LIBSSH2=OFF -DUSE_NGHTTP2=OFF -DCURL_ZSTD=OFF
-DCURL_USE_LIBPSL=OFF -DCURL_STATIC_CRT=ON -DCURL_USE_OPENSSL=ON
-DCURL_BROTLI=OFF`; set `CMAKE_INSTALL_PREFIX=$R/curl`, `OPENSSL_ROOT_DIR=$R/openssl`,
`OPENSSL_USE_STATIC_LIBS=ON`, and explicitly set `OPENSSL_INCLUDE_DIR`,
`OPENSSL_SSL_LIBRARY`, `OPENSSL_CRYPTO_LIBRARY`, `ZLIB_INCLUDE_DIR`,
`ZLIB_LIBRARY` to the freshly installed files. Restrict `PKG_CONFIG_LIBDIR`
to those installs. Reference Unix caches use pkg-config, Windows does not;
reference CA settings: Linux `/etc/ssl/certs/ca-certificates.crt` and
`/etc/ssl/certs`, Mac `/etc/ssl/cert.pem`, Windows defaults. Mac set
`-DCMAKE_OSX_ARCHITECTURES=x86_64;arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=10.13`;
Win use `mingw-x64.cmake`. `cmake --build <build>` and `cmake --install <build>`.

**OpenAL Soft:** CMake `-DLIBTYPE=STATIC -DALSOFT_EMBED_HRTF_DATA=ON
-DALSOFT_UTILS=OFF -DALSOFT_EXAMPLES=OFF -DALSOFT_BACKEND_SNDIO=OFF
-DALSOFT_BACKEND_JACK=OFF -DCMAKE_BUILD_TYPE=RelWithDebInfo`.
Linux patch `cxx_standard.patch`, set `CMAKE_POSITION_INDEPENDENT_CODE=ON`,
`CMAKE_C_FLAGS=-fno-gnu-unique`, `CMAKE_CXX_FLAGS=-fno-gnu-unique`,
`ALSOFT_REQUIRE_ALSA=ON`, `ALSOFT_REQUIRE_PULSEAUDIO=ON` (also PortAudio,
OSS and wave enabled in actual cache). Mac universal with deployment 10.13;
CoreAudio/wave enabled. For CMake 4 policy compatibility use
`-DCMAKE_POLICY_VERSION_MINIMUM=3.5`. Win verify fallback condition with
`threads_test.cc`; copy `$H/mingw-std-threads` into extracted OpenAL as
`mingw_stdthreads`, apply `mingw_stdthreads.patch`, remove the upstream
forced `CMAKE_INSTALL_PREFIX` line from `XCompile.txt` and `dllexport`
line from `CMakeLists.txt` as in the reference. Use explicit MinGW toolchain,
hidden C/C++ visibility, `ALSOFT_INSTALL=OFF`; copy build `libOpenAL32.a`
and source `include/AL` into the scratch install. Actual Win backends:
DSound, WASAPI, winmm, wave. Run ordinary build/install for Unix with
`CMAKE_INSTALL_PREFIX=$R/openal`.

**GLEW-MX:** overlay `sources/glew/auto` onto the extracted tar's `auto`
(do not replace its existing descriptors). Apply `opengl_4.6.patch`,
`cmdline_flags.patch`; Linux/Win apply `ld.patch`, Mac apply `ctx_funcs_1.patch`
before code generation. Export `PERL_USE_UNSAFE_INC=1` for the older Perl
generator. Pass `GLEW_NO_GLU=-DGLEW_NO_GLU`, `GLEW_PREFIX` and `GLEW_DEST`
pointing to the fresh install, `CFLAGS.CMDLINE=-fvisibility=hidden`; for Win
`SYSTEM=linux-mingw64 HOST=x86_64-w64-mingw32`; for Mac each slice separately
append `-mmacosx-version-min=10.9 -arch <slice>` to `CFLAGS.CMDLINE` and
pass the same flags via `LDFLAGS.CMDLINE`. Run `make <flags> extensions`
(patched no-network registry rule), apply `ctx_funcs_2.patch` on Mac **after**
generation, then `make <flags> -jN glew.lib.mx` and `make <flags> install.mx`.
Use only `libGLEWmx.a` (`libglew32mx.a` on Win, lib64 source install on Linux)
and `include/GL`; Mac merge fresh slices with `lipo -create` and compare
headers. No shared libraries, no driver/runtime changes.

Rebuild qualification still requires inspecting the regenerated config/flags,
checking archive/SDK architecture and symbols, comparing generated headers,
linking the dependency probe and the actual product, and approving a new
lock if bytes differ. In particular build-path strings, toolchain revisions,
timestamps, SDK origin and libpng/FreeType host configure detection can
prevent bitwise rebuild equivalence. Do not silently bless new hashes.
