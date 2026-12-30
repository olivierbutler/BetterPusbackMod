# P4 dependency bootstrap verification (2026-12-23)

This is the historical P4 seed verification. P5 replaces the OpenSSL
runtime-path owner using the same locked source version; see [tls/README.md](tls/README.md)
for the subsequent dependency qualification.

Scope: the dependency recipe and independent prefix. No product or
support source changes by this work, no plugin build, commit or deployment.

## Results

* Reference HEAD matches `2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413`.
  The reference SDK canonical `CHeaders`/`Libraries` file digest matches P0
  (`5f0aa29b94ff173e56ca93aec1070f8ab962e268717bbeaaf25360d867682c2a`).
* Bootstrap copied 1,062 locked files (285 MiB on disk); the immediate
  repeat bootstrap copied zero, verified all 1,062, and found no extra
  files within managed roots. No symlinks in any managed root. Referenced
  files are ordinary independent copies, including framework aliases.
* Independent seed replay: all 1,062 files copied and verified again into
  a fresh external seed-replay directory, in the pinned amd64 container with networking
  disabled, mounting only the recipe, read-only seed and fresh target.
* Lock SHA-256: `4d6e066b95c4a9f4ca334e022207edf814d922459101827be505babfb4e7545b`.
  Toolchain package-list SHA-256:
  `7f5998e2a3346d73fc0ce6313847cf1f1dd271ca36fe29ee1943a8fb0548a6ec`.
* `llvm-readobj --file-headers` inspected all members of 13 static archives
  on each of Mac, Win and Linux, plus that platform's two SDK binaries or
  import libraries. All are the expected architectures below. The Mac
  archives and SDK frameworks contain both slices.

| Target | Archive/SDK formats | Independent CMake configure and link |
| --- | --- | --- |
| Mac x86_64 + arm64 | Mach-O 64-bit x86-64 and arm64 | Pass; universal executable `check-mac/dependency_link_check` |
| Linux x86_64 | ELF64 x86-64 | Pass; `check-linux/dependency_link_check` |
| Win x64 | COFF x86-64 (SDK also COFF import members) | Pass; `check-win/dependency_link_check.exe` |

All three probe builds used the copied inputs and hash-checked imported
targets. The Linux/Win Docker builds mounted only the dependency recipe
directory (read-only) and the external prefix, using the confirmed pinned
image, with networking disabled. Mac used the full Xcode developer directory.
The probe also compile-checks major/minor/patch macros where available and
the MinGW thread fallback and FF A320 header. No probe executable was run.
The owner separately reported successful support-target builds on all
three platforms using this prefix; those are not part of this probe proof.

Architecture-member scans used LLVM, plus `lipo -archs` on every reference
Mac archive and on the completed universal probe. Undefined-symbol scans
over the copied archives (both Mac slices) found no `iconv`/`libiconv`,
`lzma_`, `cairo_` or `pixman_` imports. The Win probe's COFF import table:
`XPLM_64.dll`, `XPWidgets_64.dll`, `ADVAPI32.dll`, `CRYPT32.dll`,
`KERNEL32.dll`, `msvcrt.dll`, `ole32.dll`, `OPENGL32.dll`, `SHELL32.dll`,
`USER32.dll`, `WINMM.dll`, `WS2_32.dll`; no extra third-party DLL.
Mac `otool -L` shows the expected X-Plane install-name-relative frameworks,
system frameworks and system C++/System libraries. Linux standalone probe
has `libGL.so.1`, system libc/libm/libgcc_s/libstdc++/loader dependencies;
this is deliberately **not** the plugin `-nodefaultlibs` import profile.

## Remaining gaps

* Binary bootstrap is reproducible with the locked reference or an archived
  independent seed. Source tarballs/patches and recipe are available; no
  fresh source-only third-party rebuild has been executed. Archive hashes
  do not prove historical toolchain flags
  or bitwise reproduction. The original SDK ZIP and independently verified
  upstream hashes were not available; extracted SDK files are pinned.
* Exact Docker image ID/package inventory are recorded. Reconstructing that
  image from a historical base/package snapshot remains unqualified.
* Product migration, complete architecture-specific link-map/import/profile
  audit (including Linux unresolved host calls), entire support/behavior
  regression suite, native Windows execution, SDK/audio/GL device lifecycle,
  simulator verification, Mac minimum OS and notarization remain outside
  this dependency-only check. No claim of product-side removal closure.
* Distribution requires source/notices and LGPL static relink evaluation,
  FF A320 license clearance, support codec/license/MP3 gate, and full product
  package acceptance. This bootstrap is local only.
