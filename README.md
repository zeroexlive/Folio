# Folio 2.5.4 — development snapshot

Folio is a native C99/CMake code editor using CUI v1.5.0 and SDL2, with
json-c, SQLite, libarchive, POSIX threads, optional libvterm, and external
Git/LSP tools. It targets modern and low-end Linux machines, including ARM,
ARM64/ARMv7 cross-builds are verified under qemu-user
(see `docs/ARM.md`); real ARM hardware is not yet tested.

This is an incremental development snapshot, not a stable release. The
classic CUI editor is the default for languages it can tokenize; Folio's
own editor surface is used automatically for the other built-in and custom
syntax languages, and can be enabled for every language in Settings.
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

On 2026-12-04, the normal GUI build passed **25/25 tests** (including
libvterm integration), the core sanitizer build **24/24**, and the
UltraLite build **21/21 tests**, including
real `clangd` 20.1.2 integration (helper integration tests are excluded
in UltraLite, where the helpers are not built). The four coverage-guided
libFuzzer targets (three parsers plus CRDT operation sequences) each ran
45 seconds under ASan/UBSan with no crashes or replica divergence; see
`docs/FUZZING.md`. UltraLite measured 21,912 KiB RSS /
14,764 KiB PSS in the Xvfb benchmark.
Both GUI profiles stayed running in Xvfb smoke tests. aarch64 and armv7
cross-builds (zig cc, Alpine musl sysroots) each passed 21/21 tests under
qemu-user, the Debian arm64 glibc build 22/22, and UltraLite aarch64
20/20, with the GUI up under Xvfb in each; see `docs/ARM.md`. The .deb
package builds, installs, launches, and removes cleanly on Ubuntu 24.04.
Interactive GUI behavior, real ARM hardware, and controlled performance
benchmarks still need verification.

See:

- `docs/AUDIT.md` for the P0 audit, fixes, and remaining work.
- `docs/FUZZING.md` for coverage-guided fuzzing and clangd integration.
- `docs/ARM.md` for ARM cross-builds and qemu test setup.
- `docs/IMPLEMENTATION-STATUS.md` for feature status.
- `docs/SYNTAX-LANGUAGES.md` for built-in/custom syntax highlighting.
- `ULTRALITE.md` for the private SDL profile and memory measurements.
- `TEST-RESULTS.txt` for the latest recorded test run.

## Feature summary

Implemented or partially implemented areas include session/dirty-buffer
recovery, Explorer file operations,
workspace search, syntax highlighting for 130+ built-in languages plus
user-defined JSON language definitions, themes and file-icon themes, Git status/diff/log/graph and
basic stage/commit/branch/team operations, multi-document LSP with
diagnostics/completion/hover/definition/references/limited rename/semantic
tokens, Markdown and saved-file diff, read-only hex/SQLite/archive/JSON/image
previews, disk-usage reporting, tasks, an optional libvterm PTY terminal, and
a small CommonJS extension API subset.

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

Not complete: Tree-sitter, full docking, graphical icon packs,
caret-anchored LSP popups, full workspace rename, editable hex, disk treemap,
remote workspaces, updater, VS Code extension compatibility, and
hosted collaboration. See
`docs/PHASE5-5-OPTIONAL-EXTENSIONS-REVIEW.md` for the Phase 5.5 gates and
`docs/PHASE5-COLLABORATION.md` for the Phase 5 design and
`docs/PHASE5-DEPENDENCY-EVALUATION.md` for dependency decisions.

Folio is licensed under the Apache License, Version 2.0. See `LICENSE`
and `NOTICE`; third-party components remain under their own licenses
(see `THIRD-PARTY-NOTICES.md`).
