# Folio 2.5.4 — development snapshot

Folio is a native C99/CMake code editor using CUI v1.5.0 and SDL2, with
json-c, SQLite, libarchive, POSIX threads, optional libvterm, and external
Git/LSP tools. It targets modern and low-end Linux machines, including ARM,
but ARM builds are not yet verified.

This is an incremental development snapshot, not a stable release. The
classic CUI editor is the default; the advanced editor is experimental.
Documents are currently limited to 1 MiB.

## Build on Ubuntu

Normal SDL2 GUI:

```sh
./scripts/install-deps-ubuntu.sh
./scripts/build.sh
./build/folio
```

UltraLite private static SDL2 / CPU-rendering profile:

```sh
./scripts/install-deps-lite-ubuntu.sh
JOBS=2 ./scripts/build-ultralite.sh
./build-lite/folio
```

Core-only tests, without GUI or a CUI checkout:

```sh
cmake -S . -B build-core -DFOLIO_CORE_ONLY=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-core -j2
ctest --test-dir build-core --output-on-failure
```

Core tests with AddressSanitizer and UndefinedBehaviorSanitizer:

```sh
cmake -S . -B build-core-sanitizers \
  -DFOLIO_CORE_ONLY=ON -DFOLIO_SANITIZERS=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build build-core-sanitizers -j2
ctest --test-dir build-core-sanitizers --output-on-failure
```

To reuse a local CUI v1.5.0 checkout, set `FOLIO_CUI_DIR` to its absolute
path. Set `FOLIO_OFFLINE=ON` to fail instead of downloading CUI/SDL.

Coverage-guided parser fuzzing (Clang/libFuzzer) and the required-clangd
integration test are documented in `docs/FUZZING.md`:

```sh
cmake -S . -B build-fuzz -DCMAKE_C_COMPILER=clang \
  -DFOLIO_CORE_ONLY=ON -DFOLIO_FUZZERS=ON -DFOLIO_REQUIRE_CLANGD=ON
cmake --build build-fuzz -j2
ctest --test-dir build-fuzz -R clangd_integration --output-on-failure
./scripts/run-fuzzers.sh build-fuzz 15
```

## Current verification

On 2026-12-04, the core sanitizer and normal GUI builds each passed
**26/26 tests** and the UltraLite build passed **22/22 tests**, including
real `clangd` 20.1.2 integration (helper integration tests are excluded
in UltraLite, where the helpers are not built). The five coverage-guided
libFuzzer parser targets each ran 15 seconds under ASan/UBSan with no
crashes; see `docs/FUZZING.md`. UltraLite measured 21,932 KiB RSS /
16,899 KiB PSS in the Xvfb benchmark.
Both GUI profiles stayed running in Xvfb smoke tests. Interactive GUI
behavior, ARM, packaging on a clean system, and controlled performance
benchmarks still need verification.

See:

- `docs/AUDIT.md` for the P0 audit, fixes, and remaining work.
- `docs/FUZZING.md` for coverage-guided fuzzing and clangd integration.
- `docs/IMPLEMENTATION-STATUS.md` for feature status.
- `ULTRALITE.md` for the private SDL profile and memory measurements.
- `TEST-RESULTS.txt` for the latest recorded test run.

## Feature summary

Implemented or partially implemented areas include session/dirty-buffer
recovery, Explorer file operations,
workspace search, themes and file-icon themes, Git status/diff/log/graph and
basic stage/commit/branch/team operations, multi-document LSP with
diagnostics/completion/hover/definition/references/limited rename/semantic
tokens, Markdown and saved-file diff, read-only hex/SQLite/archive/JSON/image
previews, disk-usage reporting, tasks, an optional libvterm PTY terminal, and
a small CommonJS extension API subset.

Phases 5.1-5.2 add an optional assistant: one OpenAI-compatible provider
profile, credential references (none, environment variable, or Secret
Service item), explicit selection/file/all-open-files/diagnostics context
manifest and exact preview, streaming, cancellation, usage, structured
errors, and reviewed structured edit proposals. Proposals are diffed,
preflighted across every selected document, applied only to dirty in-memory
buffers as one undo group, and never saved automatically. Networking and
credential lookup live only in `folio-assistant-host`, built by
`scripts/build.sh` or `-DFOLIO_ASSISTANT_HOST=ON`; the editor and UltraLite
profile do not link libcurl or libsecret. No assistant tools are
implemented.

Phases 5.3-5.4 add collaboration: optional `folio-collab-host` and
self-hostable `folio-collab-relay`, explicitly shared text documents with
multi-document mapping (further shared documents map to new tabs only on
request; unmapping is local only),
owner/editor/viewer invite codes with expiry, encrypted document and
presence payloads, presence initials/cursor state, reconnect with a bounded
offline queue, participant revocation, room-key epoch rotation, room
deletion, and a bounded run-based RGA CRDT. Remote edits mark buffers dirty
and never save, commit, or push automatically. Build with
`scripts/build.sh` or `-DFOLIO_COLLAB_HOST=ON`. Plain `ws://` is
loopback-only; non-loopback relays require `wss://` TLS. With
`--data-dir`, the relay persists rooms, invite hashes, encrypted updates,
and audit metadata in SQLite. See `docs/RELAY.md` for self-hosting,
retention, backup/restore, and systemd packaging. The editor and UltraLite
profile do not link libwebsockets or libsodium.

Not complete: Tree-sitter, ACP, full docking, graphical icon packs,
caret-anchored LSP popups, full workspace rename, editable hex, disk treemap,
remote workspaces, updater, VS Code extension compatibility, assistant
tools, and hosted collaboration. See
`docs/PHASE5-5-OPTIONAL-EXTENSIONS-REVIEW.md` for the Phase 5.5 gates and
`docs/PHASE5-ASSISTANT-COLLABORATION.md` for the Phase 5 design and
`docs/PHASE5-DEPENDENCY-EVALUATION.md` for dependency decisions.

No project license file is present yet. A license must be chosen before
public distribution.
