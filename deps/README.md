# BPB dependency owner (P5 TLS)

This directory contains the independent BPB dependency owner. No libacfutils code, archive, Qt
build stage or redist is an input to the imported targets. OpenSSL 3.5.0
has been rebuilt from the locked source and existing lifecycle patch with
an independent logical prefix. All remaining dependency bytes match P4.
The original P4 lock is retained unchanged as `manifest.p4`.

## Binary bootstrap and replay

From the BPB plugin checkout (Python 3.9+ and Bash; TLS reconstruction
requires Python 3.11+):

```sh
./deps/build_deps.sh bootstrap --seed /absolute/verified/dependency-seed \
    --prefix /absolute/target/deps
./deps/build_deps.sh verify --prefix /absolute/target/deps --architectures
```

The verified seed is mandatory for bootstrap. There is no reference checkout
fallback; `--reference` and legacy `capture-manifest` are rejected. The default
destination is `.bpb-deps` in the checkout; use `--prefix /absolute/independent/root`
for alternate locations. `--platform mac-64|win-64|linux-64|all` selects
platform artifacts; shared SDK, headers and source inputs always accompany
the selection. `--architectures` uses LLVM's `llvm-readobj` (PATH or explicit
`--llvm-readobj`) to inspect each archive member and SDK binary/import object.

The seed is not included in this repository. For maintainer qualification,
request the manifest-matched seed inputs from the contributor, subject to
each owner's redistribution terms. The source and relink companion format
in [relink/README.md](relink/README.md) explains how to reconstruct the
prefix from the two companion archives, when those archives are authorized
for distribution. The external FlightFactor SharedValue header must be
obtained separately from the pinned reference and verified against
`manifest`; it must not be copied into public seed or companion archives
without permission. The old seed preparation and independently reproduced
TLS archive procedure are documented in [tls/README.md](tls/README.md).
Until a matching seed can be supplied under the applicable terms, a fresh
maintainer build remains a qualification prerequisite, not a claim of
standalone source-only dependency reconstruction.

The bootstrap checks every selected seed hash and any existing destination
before copying. It copies regular bytes, not symlinks or hardlinks.
Mismatches are fatal, not an instruction to replace or delete anything.
Identical files are reused. The checked-in `manifest` is authoritative;
its provenance column distinguishes P4 inputs from independent OpenSSL
rebuild outputs. A P4 seed cannot satisfy the new lock. No `.pc`, `.la`,
generated Makefiles, CMake package configurations or hidden reference search
paths are copied into the usable prefix.

An independent prefix can itself be archived or copied to another machine.
To recreate byte-identical inputs using a copied seed (the two directories
must be disjoint):

```sh
./deps/build_deps.sh bootstrap --seed /absolute/verified/dependency-seed \
    --prefix /absolute/target/deps
./deps/build_deps.sh verify --prefix /absolute/target/deps
```

The lock and metadata remain in version control; the 285 MiB dependency
payload is not tracked in Git. Preserve the seed for reproducibility; a
source-only rebuild of the entire stack is a separate P6 qualification,
see [REBUILD.md](REBUILD.md). The executed OpenSSL recipe and differential
tests are in [tls/](tls/README.md). Retain a separate seed matching `manifest.p4`
for rollback; do not overwrite that seed to promote a later dependency lock.

## Prefix and CMake contract

```text
.bpb-deps/
  mac-64/<owner>/{include,lib}/      # universal x86_64 + arm64
  win-64/<owner>/{include,lib}/      # x86_64 MinGW
  linux-64/<owner>/{include,lib}/    # x86_64 ELF
  sdk/4.1.1/{CHeaders,Libraries,README.txt,license.txt}
  headers/{cglm/include,FF_A320,mingw-std-threads}/
  sources/                          # pinned source tarballs, patches, descriptors
```

For subsequent integration, after `project(... LANGUAGES C CXX)` and before
defining/linking the consumer, pass `-DBPB_DEPS_ROOT=/absolute/path/to/deps`
and include the module:

```cmake
include("${CMAKE_CURRENT_LIST_DIR}/../deps/BPBDependencies.cmake")
target_link_libraries(bp PRIVATE BPB::Dependencies)
```

The module selects platform from the target toolchain, requires 64-bit,
checks compiler targets for Linux/Windows, requires explicit Mac architecture
selection (product: `-DCMAKE_OSX_ARCHITECTURES=x86_64;arm64`), checks hashes
of all selected platform, SDK and standalone header files, and requires
each archive/header to appear in the lock. No system-library discovery for
the third-party archives or X-Plane SDK. `BPB_DEPS_PREFIX`, `BPB_SDK_ROOT`,
and `BPB_HEADERS_ROOT` are exposed for explicit includes if needed.

| Target | Owner in platform prefix | Interface links |
| --- | --- | --- |
| `BPB::Zlib` | zlib | |
| `BPB::PNG` | png | Zlib |
| `BPB::FreeType` | freetype | Zlib (no PNG/bzip2/HarfBuzz) |
| `BPB::PCRE2` | pcre2 | |
| `BPB::XML2` | xml2 | Winsock on Windows |
| `BPB::Crypto`, `BPB::SSL` | openssl | SSL -> Crypto; Windows crypto/net libs |
| `BPB::Curl` | curl | SSL, Crypto, Zlib, platform HTTP/TLS system libs |
| `BPB::Ogg`, `BPB::Opus`, `BPB::OpusFile` | ogg, opus, opusfile | OpusFile -> Opus, Ogg (no HTTP) |
| `BPB::GLEW` | glew | Mac OpenGL; Windows opengl32/glu32; Linux host GL/GLX |
| `BPB::OpenAL` | openal | platform audio, threads/system providers |
| `BPB::SDK` | sdk/4.1.1 | XPLM, XPWidgets on Mac/Win only; Linux host imports |
| `BPB::CGLM`, `BPB::FFA320`, `BPB::MinGWThreads` (Win only) | headers | header-only |
| `BPB::Platform` | system | existing platform libraries, Threads, Linux m/dl |
| `BPB::Dependencies` | all above | aggregate in caller/provider order |

Targets supply static-library defines (`GLEW_STATIC`, `GLEW_MX`,
`AL_LIBTYPE_STATIC`, `CURL_STATICLIB`, `PCRE2_STATIC`,
`PCRE2_CODE_UNIT_WIDTH=8`, `LIBXML_STATIC`) and include directories, including
legacy unqualified AL and Opus header includes. The product still owns XPLM
feature defines, platform defines, visibility, `-nodefaultlibs`/bundle flags,
and actual product source list. Do not retain the old GLEW build-DLL define.
The Linux SDK `.so` files are pinned inputs, never linked by `BPB::SDK`.
The Linux GLEW target intentionally does not add `libGL` to the product.
Standalone non-X-Plane clients must provide GL after GLEW.

Cairo/Pixman, iconv and LZMA are not imported. The XML configuration excludes
iconv/LZMA/zlib/HTTP/FTP; no undefined symbols from the four removed library
families were found in the copied archives. Product-side residual references
and full link-map/host import closure remain a separate gate.

## Checks and boundaries

`check/` is an isolated configure/header/link probe, not the plugin, support
tests or simulator. The executable must **not** be run. It references
representative symbols in all 13 archives, checks available header version
macros, and references SDK symbols on Mac/Win. The Linux probe explicitly
adds system GL as it is an executable, not an X-Plane bundle.

Example native Mac command (explicit deployment target is for this probe):

```sh
DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer \
cmake -S deps/check -B "$PWD/.bpb-deps/check-mac" \
  -DBPB_DEPS_ROOT="$PWD/.bpb-deps" \
  '-DCMAKE_OSX_ARCHITECTURES=x86_64;arm64' -DCMAKE_OSX_DEPLOYMENT_TARGET=27.2
cmake --build "$PWD/.bpb-deps/check-mac"
```

From the plugin checkout, for Linux and Windows, mount only this directory
and the independent prefix (no reference checkout; no network):

```sh
docker run --rm --platform linux/amd64 --network none \
  -v "$PWD/deps:/recipe:ro" -v "$PWD/.bpb-deps:/deps" \
  sha256:75864ad8e87647a428ad15ad9d4727ff985882af5a4667f5b15038952c6f7b84 \
  cmake -S /recipe/check -B /deps/check-linux -DBPB_DEPS_ROOT=/deps
docker run --rm --platform linux/amd64 --network none \
  -v "$PWD/deps:/recipe:ro" -v "$PWD/.bpb-deps:/deps" \
  sha256:75864ad8e87647a428ad15ad9d4727ff985882af5a4667f5b15038952c6f7b84 \
  cmake -S /recipe/check -B /deps/check-win -DBPB_DEPS_ROOT=/deps \
  -DCMAKE_TOOLCHAIN_FILE=/recipe/mingw-x64.cmake
```

Then use the same mounts/image for `cmake --build /deps/check-linux` and
`cmake --build /deps/check-win`. This does not run either executable.

See [VERIFICATION.md](VERIFICATION.md) for what was actually checked and
[REBUILD.md](REBUILD.md) for version, source, patch, license and toolchain
provenance and independent source reconstruction instructions.
