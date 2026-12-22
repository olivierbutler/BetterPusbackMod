# Airport catalog provenance and validation

The compact parser is an independent C++ implementation of the airport and
ramp subset used by BetterPushback. It derives the selection, geometry and
serialization semantics from libacfutils, CDDL-1.0, Copyright 2023 Saso
Kiselkov, revision `2b10d83b78b8dc6f9a8e94bcfea0d4d3c9b85413`.
The original license accompanies the source in COPYING.
The metadata-cache design was inspired by an existing source-cache strategy;
no private aircraft code or data is incorporated.

| Functions | libacfutils reference |
|---|---|
| APT blocks, metadata, runways and ramps | airportdb.c:655-688,765-920,1209-1392,1462-1699 |
| Validation and normalized runway identifiers | helpers.h:90-235; airportdb.c:439-465,557-584,1115-1137 |
| ECEF and projected runway geometry | geom.c:38-78,115-155,227-281,536-543,829-892,1371-1773 |
| Displaced thresholds and VGSI | airportdb.c:925-1102,2750-2809,2844-2867 |
| CIFP eligibility and overrides | airportdb.c:1810-1923 |
| Compact projection and legacy reread semantics | airportdb.c:389-397,1115-1137,1209-1392,1705-1794,2502-2608 |

The parser bounds input lines, preserves selected-file order, and publishes
only complete results. It retains legacy float promotion and tile query
semantics, including ramp names, positions, headings and gate identity hashes.
Malformed or incomplete input may fail explicitly rather than triggering a
legacy assertion.

## Running the tests

The standalone fixtures exercise parser semantics, selected-source cache
reuse, corrupt snapshots, source changes, writer contention, metadata-only
changes, and lifecycle and command gating. Run:

```sh
python3 tests/run_airport_catalog_parser_tests.py
python3 tests/run_airport_catalog_cache_tests.py
python3 tests/run_airport_cache_shell_tests.py
python3 tests/run_airport_cache_activation_tests.py
python3 tests/run_reload_safety_tests.py
```

For comparison against the pinned legacy library, build libacfutils and set
`BPB_TEST_LIBACFUTILS` to its checkout directory, then run the parser and
`run_airport_catalog_inprocess_tests.py` again. The latter covers actual
in-plugin initialization, warm reuse, invalidation, forced rebuild and
preservation of the old cache. These runners accept optional read-only local
scenery fixtures; their generated data remains in temporary directories.

Warm reuse ignores metadata-only change timestamps but still compares file
identity, provider and role, sizes, modification times and AIRAC. Strict
metadata checks still protect file reads and publication against concurrent
changes. A forced rebuild is available for deliberate edits preserving both
size and modification time.
