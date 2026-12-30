# BetterPushback P5 source and relink companions

These are paired with the exact version and XPL digests in `release.json`.
They are intended to make the statically linked LGPL OpenAL and MP3 decoder
replaceable without changing or recompiling the rest of the BPB plugin.
The source bundle contains the product source, the original locked dependency
source inputs, patches, and the OpenAL build recipe. The relink bundle contains
the corresponding object files, other static archives, SDK link inputs, and
the original platform link order. `SHA256.json` identifies every member.
The source's `compiled-source.json` distinguishes the exact compiled source
hash from the supplied source hash where a contributor notice was appended.
No proprietary FlightFactor header, private Zibo project, or runtime audio/
model assets are included in these companions. The unchanged runtime assets
are separate from code relinking. Keep all existing copyright notices.

## Procedure

Extract both ZIPs to a directory; below `S` is `BetterPushback-source`, `R`
is `BetterPushback-relink`, and `W` is a new writable scratch directory.
Use the native macOS toolchain or the documented amd64 Linux toolchain
(GCC 11.4, MinGW GCC 10-win32, CMake 3.22.1). On macOS use Xcode/Clang, CMake,
and the system SDK. Cross targets can be built inside the established Linux
image identified in `product/deps/REBUILD.md`. On a different toolchain,
users may need to supply CC, CXX, AR and RANLIB matching the shipped objects.

To rebuild OpenAL, run on the appropriate toolchain, optionally modifying the
provided upstream source/patches first:

```sh
bash "$S/rebuild_openal.sh" mac-64 "$S/dependency-inputs" "$W/openal-mac"
bash "$S/rebuild_openal.sh" linux-64 "$S/dependency-inputs" "$W/openal-linux"
bash "$S/rebuild_openal.sh" win-64 "$S/dependency-inputs" "$W/openal-win"
```

The output is the static archive in `build/` under each target's build
directory. OpenAL's default sound backend configuration follows the original
build. To apply recipient modifications after the original release patches,
set `BPB_OPENAL_EXTRA_PATCH` to a patch file for the extracted OpenAL tree.
To rebuild the embedded MP3 decoder, optionally modify
`$S/product/src/support/minimp3.c` and its headers. Run the respective command:

```sh
python3 "$R/relink.py" --platform mac-64 --output "$W/relink-mac" \
  --openal "$W/openal-mac/build/libopenal.a" --mp3-source "$S/product/src/support"
python3 "$R/relink.py" --platform linux-64 --output "$W/relink-linux" \
  --openal "$W/openal-linux/build/libopenal.a" --mp3-source "$S/product/src/support"
python3 "$R/relink.py" --platform win-64 --output "$W/relink-win" \
  --openal "$W/openal-win/build/libOpenAL32.a" --mp3-source "$S/product/src/support"
```

Omit either replacement option to reuse that component's original object or
archive. The default commands also work without any replacement to verify
the relink kit. An output directory must be new and outside the kit. The
script verifies its inputs and then audits the resulting XPL's loader/link
contract. It never writes to the original plugin or installs the result.
The frozen audit is a check of the BPB default ABI; user modifications which
intentionally add new external imports may require adapting that check.
For Linux/Windows on a Mac host, mount the extracted companions read-only
and a scratch output directory writable in the amd64 build environment.

The recipients may modify the LGPL components, relink the combined work
for their own use, and reverse engineer it for debugging those changes.
See the included LGPL and CDDL texts and third-party notices.

## Complete product source build (optional, independent of object relinking)

See `product/deps/REBUILD.md` and `product/deps/README.md`. The verified seed
is split across the two packages: merge `dependency-inputs/` from the source
companion into a copy of the relink companion's `deps/` directory. The
original manifest remains authoritative. Acquire the external FlightFactor
`acf_apis/FF_A320/SharedValue.h` API input separately from the pinned original
libacfutils checkout `2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413`, subject to
its terms, and place it at `headers/FF_A320/SharedValue.h` in the reconstructed
prefix. The expected hash is in `product/deps/manifest`. This header is not
required for the object-based relink path above. Runtime assets, test data,
and original editable model sources are outside the compiler/link inputs of
the source companion; where needed use the corresponding BPB project version.
A full source-from-scratch rebuild of every independent third-party archive
is not implied by the verified relink route.

## Create another matching companion pair

From a qualified P5 build checkout with all three retained CMake object
directories, invoke `product/deps/relink/make_supplements.py` (or the same
script in the source checkout) with `--repo`, `--compiled-checkout`,
`--prefix`, `--notices` pointing to the matching runtime package directory,
and a new `--output` outside the repository. The generator verifies the
locked dependency prefix, source correspondence, and the three original XPL
link contracts. Separately test the replacement procedure for the specific
release before supplying the companions publicly.

Public distribution also requires a transaction-bound inventory proving the
retained objects and link commands produced the exact qualified XPLs (a
failed later build may otherwise overwrite intermediates), review of
embedded build paths in the archives and XPLs, and qualification of the
supported macOS deployment target. These are release prerequisites, not
claims established by the current local source migration.
