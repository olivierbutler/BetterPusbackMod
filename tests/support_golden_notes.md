# P1-P4 support golden tests (P5)

`BPB_TEST_MIGRATION=1 ./tests/run_all_tests.sh` enables the P5-only exact
product source projection and controller parity guard. The regular regression
suite runs `run_support_golden_tests.py`, which builds the current support sources
against the independent dependency prefix and SDK mocks. Neither needs the
libacfutils checkout. The explicit differential runners remain available for
cross-checking changes against the old owner.

## Fixture provenance

`support_golden.json` was captured from the pinned libacfutils source commit
`2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413`, not from the replacement. Each
of macOS arm64, macOS x86_64, Linux x86_64 and Windows x86_64 has 37 trace
hashes covering 49,527 lines: C and C++ ABI, P1-P3 functional traces, ten
translation catalogs, dataref SDK calls, clock/log, 356 shipped audio assets
in 18 fixed batches (including PCM and audio/widget SDK call traces), and
four MP3 PCM fixtures. The MP3 reference uses the pinned decoder at frame
level rather than the old unsafe MP3 loader. The synthetic codec inputs are
the existing P4 qualification fixtures, generated using
`generate_support_mp3_fixtures.py`; no encoder is needed to run the tests.
Fixture sources, asset bytes, translation catalogs and codec inputs are
bound by the manifest's `inputs_sha256`.
The original French and Simplified Chinese catalogs are frozen under
`support_p4/fixtures/locale/` for the golden test only; the upstream
product catalogs are not changed by the support migration.

Trace hashes are platform-specific, based on exact output bytes except for
CRLF-to-LF stream framing. No numerical tolerances or value normalization are
used. Each of the five negative dataref scenarios has an exact reference
process return code: `-6` (SIGABRT as reported by subprocess) on both macOS
architectures and Linux, and `32768` (Process.ExitCode) on Windows. The
Windows values were captured from the reference executables in the guest,
not inferred from a nonzero result. Candidate-only fixture assertions also
cover RIFF bounds, GLEW thread contexts, audio cleanup on errors, incompatible
Opus links and MP3 safety; RIFF and MP3 use sanitizers on POSIX hosts.

The original Windows oracle qualification used actual guest execution. The golden capture uses
those qualified oracle executables and records their SHA-256 identities.
Candidate Windows execution instead requires freshly built executables with
a manifest binding current support sources, golden fixture inventory and
each executable. An old qualification candidate without that manifest is
not accepted.

## Running and reviewing

Run the oracle-free check with `python3 tests/run_support_golden_tests.py
--deps .bpb-deps` (add `--arch x86_64` on Apple Silicon for the Intel
profile). The same command runs in the Linux x86_64 test container with only
the repository and independent dependency prefix mounted.

For Windows cross-compilation, use the x86_64 MinGW C and C++ compilers and
`--emit-windows-support` with an empty output directory. For example, inside
the test container with the source, dependencies and output filesystem
mounted at `/repo`, `/deps` and `/out`:

```sh
cd /repo
CC=x86_64-w64-mingw32-gcc CXX=x86_64-w64-mingw32-g++ \
  python3 tests/run_support_golden_tests.py --deps /deps \
  --emit-windows-support /out/win-golden
```

On the macOS host, pass the resulting directory (under the shared home
directory) to `--windows-executables` to run the same fixtures, including
all five negative cases, in the local Windows VM. The runner verifies the
manifest against the current source and all executable hashes first.

Explicit reference capture: `python3 tests/run_support_golden_tests.py
--deps .bpb-deps --capture-reference /path/to/pinned/libacfutils`. Add the
Intel architecture flag or run in the corresponding Linux environment.
For Windows capture, add `--windows-executables
/path/to/reference/win-tests` to the explicit reference command. Capture
prints a profile JSON record; it does not overwrite the golden manifest.
Review any proposed fixture or golden changes against the pinned reference,
never regenerate expectations from the replacement. The P5 product
projection is an independent exact pre-cutover gate, not a way to compile
historical sources in place of current adapters.
