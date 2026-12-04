# Coverage-guided fuzzing

Folio's untrusted-input parsers have libFuzzer targets built with
AddressSanitizer and UndefinedBehaviorSanitizer. Fuzzing requires Clang
with the compiler-rt libFuzzer runtime (`clang` and `libclang-rt-dev`
on Ubuntu).

Build the targets:

```sh
cmake -S . -B build-fuzz \
  -DCMAKE_C_COMPILER=clang \
  -DCMAKE_BUILD_TYPE=Debug \
  -DFOLIO_CORE_ONLY=ON \
  -DFOLIO_FUZZERS=ON \
  -DFOLIO_REQUIRE_CLANGD=ON
cmake --build build-fuzz -j2 \
  --target folio-fuzz-helper folio-fuzz-collab-batch \
  folio-fuzz-collab-presence folio-fuzz-crdt-sequence folio-language-test
```

Run every target for 15 seconds each (the CI budget), or pass a longer
per-target budget for a local campaign:

```sh
./scripts/run-fuzzers.sh build-fuzz 15
./scripts/run-fuzzers.sh build-fuzz 300
```

Targets and seed corpora:

| Binary | Parser surface | Seeds |
| --- | --- | --- |
| `folio-fuzz-helper` | Helper envelope and Content-Length frames | `tests/fuzz/corpus/helper/` |
| `folio-fuzz-collab-batch` | Collaboration CRDT batch JSON | `tests/fuzz/corpus/collab-batch/` |
| `folio-fuzz-collab-presence` | Collaboration presence JSON and base64 | `tests/fuzz/corpus/collab-presence/` |
| `folio-fuzz-crdt-sequence` | CRDT operation sequences: two replicas generate insert/delete ops, exchange them reordered with duplicates, and must converge | `tests/fuzz/corpus/crdt-sequence/` |

On 2026-12-04 all four targets ran 45 seconds each under ASan/UBSan
(about 6.7M units total; 71k CRDT sequences) with no crashes or
divergence.

Generated corpus entries accumulate under `build-fuzz/fuzz-corpus/`;
crash artifacts are written to `build-fuzz/fuzz-artifacts/`. Reproduce a
crash by passing the artifact file to the same binary. Add minimized
regressions to the matching seed corpus when they cover a new parser
path.

The deterministic `fuzz_smoke` CTest remains in normal builds so parser
entry points stay exercised without Clang. It complements, and does not
replace, these coverage-guided targets.

## clangd integration

`FOLIO_REQUIRE_CLANGD=ON` makes configuration fail when `clangd` is not
in `PATH`; the `clangd_integration` CTest then exercises initialize,
definition, hover, completion, semantic tokens, diagnostics after
`didChange`, multi-document sync, and LSP buffer growth against the real
server:

```sh
ctest --test-dir build-fuzz -R clangd_integration --output-on-failure
```
