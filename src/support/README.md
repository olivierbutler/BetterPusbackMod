# Private BPB support modules (migration P1-P4)

These are the private support modules enabled in the P5 plugin. Do not mix
the old and the new dataref registry, container, or RNG owners in one plugin.
P1-P5 adaptations are by wahltho (2026); individual source notices record
the contributor without replacing the original copyright notices.

## Provenance

The public BPB CDDL license in ../../COPYING applies to these extracted
modules. Preserve the individual notices and the Zibo and BPB reference
provenance when distributing them.

* Zibo X-RAAS compatibility and geometry: private Zibo checkout commit
  `0b0dff226437b8d64eca72b6d4f2f4f376f21646`,
  `zibomod/raas/xraas_compat.h`, `xraas_geom_local.c/.h`. Clock and
  dataref candidates `xraas_time` and `xraas_dr` were compared; BPB needs
  the unsigned realtime/monotonic/QPC and double/array/registration
  contracts, respectively.
* BPB reference: libacfutils `2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413`.
  The differing geometry expressions, extra geometry functions, math,
  allocation, assertions, clock, and log format come from this reference.
  The intrusive AVL/list algorithms, file/path and parser helpers, dataref
  conversions and SDK callback/notification logic, config FILE parser and
  Base64 helper, ACF property reader, PO parser, locale tables, and CRC64
  RNG are extracted from the corresponding reference modules. The unused
  command registry, gzip/buffer config API and general lib dependencies
  are not carried forward.
* P4 audio, RIFF and widget helpers and the GLEW-MX TLS adapter derive from
  the same pinned BPB reference. The embedded MPEG Layer III decoder
  derives from Fabrice Bellard and Martin J. Fiedler (LGPL 2.1 or later);
  retain its individual source notices and satisfy its distinct static-link
  distribution requirements. No product or third-party audio assets were
  changed.
* The BPB MP3 frame-loader (`mp3_pcm.c/.h`) is CDDL-1.0; the adapted
  standard-libc shim retains its original public-domain provenance. The
  legacy `minimp3.c/.h` decoder remains LGPL-2.1-or-later.
  Its license text is included in [LICENSE-LGPL-2.1.txt](LICENSE-LGPL-2.1.txt);
  it is not relicensed under the product CDDL.

Use the BPB-specific aliases and the single plugin CRT. Do not install
`acfutils/` shadow headers. Include private headers by path, not by adding
the support directory to the system include search path. The eventual
product target must use the same release assertion profile as the pinned
reference library; in particular, list C assertions must remain active
when DEBUG and NDEBUG are both defined.

## Verification

`python3 tests/run_support_differential_tests.py --oracle /path/to/pinned/libacfutils`
builds separate temporary reference and replacement test executables. It
does not build the plugin. Optional `--sdk`, `--arch x86_64` (macOS),
`--release` (no DEBUG), `CC`, `CXX`, `BPB_TEST_CFLAGS` and
`BPB_TEST_LDLIBS` select the test environment.

The runner checks the source pin, compares numerical, config, filesystem,
translation, clock, log, RNG, and SDK-call traces, and compiles the replacement
C/C++ headers against sizes, alignments, and offsets emitted by the oracle.
The SDK mock is below the adapter, not a stub of the adapter.

P4 audio/graphics/codec verification (generate fixtures in an independent scratch directory):

```sh
python3 tests/generate_support_mp3_fixtures.py /path/to/codec-fixtures
python3 tests/run_support_p4_tests.py --deps "$PWD/.bpb-deps" \
    --codec-fixtures /path/to/codec-fixtures --arch arm64
```

Use the corresponding macOS x86_64, Linux, and MinGW cross configurations;
see `deps/README.md`. The P4 runner compares all packaged audio clips against
the original decoder/OpenAL wrapper, compares valid MP3 frame PCM against
the original frame decoder (not the faulty legacy loader), checks invalid
input, and uses SDK/OpenAL spies plus a GLEW per-thread context test.
`tests/support_p4/CMakeLists.txt` compiles the explicit support-source list
against the independent hash-locked dependency targets, including the
two's-complement compiler option for the retained fixed-point MP3 decoder.

This is the support-module gate, not the full controller or simulator
acceptance gate. The P5 integration tests must also drive the actual
product controller and owner lifecycle code through these adapters. Native
Windows execution and the final all-platform standalone dependency/link
audit remain mandatory. No Windows native acceptance is implied by a
MinGW syntax check. The currently deployed BPB is unchanged.
