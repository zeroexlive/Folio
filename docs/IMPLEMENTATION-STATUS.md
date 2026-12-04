# Folio 2.5.4 implementation status

Date: 2026-12-04

Folio 2.5.4 is a development snapshot, not a stable release. Phase 6 hardening added third-party notices, stale-binary/license packaging checks, install/upgrade/remove testing, parser fuzz-smoke, and theme contrast tests; coverage-guided libFuzzer
targets and real clangd integration were verified on 2026-12-04;
license, ARM, and real-hardware gates remain open. Feature names in
the UI are not proof of completeness; this document distinguishes tested core
behavior from GUI integration that has only been smoke-tested.

## Verified

- Coverage-guided libFuzzer targets for the helper, collaboration
  batch/presence/base64, assistant proposal, and assistant SSE parsers
  (`docs/FUZZING.md`), each run 15 seconds under ASan/UBSan on
  2026-12-04 with no crashes after fixing the two defects below.
  Fuzzing found and fixed a length-ignoring presence JSON parse
  (heap-buffer-overflow on non-NUL-terminated input) and an assistant
  proposal parse that left its output uninitialized on empty input.
- Real `clangd` 20.1.2 integration passed on 2026-12-04 (initialize,
  definition, hover, completion, semantic tokens, diagnostics,
  multi-document sync, buffer growth). It exposed and fixed an LSP
  `Content-Length` validation bug that rejected every server message.
- Core-only ASan/UBSan build with assistant helper: 18/18 tests passed,
  excluding optional `clangd_integration` when `clangd` is absent.
- Normal SDL2/CUI GUI build with assistant helper: compiled, 18/18 tests
  passed, Xvfb smoke test stayed running.
- UltraLite private static SDL2 build: compiled, 17/17 tests passed
  (assistant-helper integration excluded), Xvfb smoke test stayed running,
  no shared SDL/OpenGL/Mesa/LLVM/libcurl/libsecret mappings. Benchmark:
  21,060 KiB RSS / 14,378 KiB PSS.
- Production Explorer filesystem operations are dirfd-relative after
  canonicalization and covered by `tests/test_explorer_fs.c`.
- LSP UTF-16 conversion covers LF, CRLF, CR, astral characters, and invalid
  UTF-8 sequences.
- Session recovery restores dirty and untitled buffers, cursor, language
  mode, and the active document by stable ID; legacy FOLIO1 sessions load.
- Git status, branch, graph, and commit-detail results are tagged by
  generation and repository root; stale output is discarded.
- LSP responses are queued by request ID; malformed messages are protocol
  failures.
- Previews support cooperative cancellation, a 5-second deadline, and a
  64 MiB archive decompressed-byte budget.
- Extension downloads validate every Open VSX redirect hop; VSIX extraction
  counts actual streamed bytes and publishes without replacing an existing
  extension.

## Implemented or partially implemented

- Classic CUI editor by default; experimental advanced editor with piece
  table, multiple cursors, folding, undo/redo, and incremental lexing.
- Explorer create/rename/duplicate/delete, workspace search, Quick Open,
  themes, file-icon themes, settings, and keybindings.
- Git status/diff/log/graph, stage/unstage/commit/branch, and fetch/pull/push
  team operations through the external `git` executable.
- Multi-document LSP, diagnostics, completion, hover, definition, references,
  limited rename, and semantic tokens.
- Markdown preview, saved-file diff, read-only hex/SQLite/archive/JSON/image
  previews, and workspace disk-usage reporting.
- Tasks, output console, and optional libvterm interactive PTY terminal.
- Small CommonJS extension API subset with Open VSX download/install support.
- Optional Phase 5.1-5.2 assistant with one OpenAI-compatible profile,
  credential references, explicit context manifest/preview, streaming,
  cancellation, usage, errors, and structured edit-proposal review.
  Proposals carry document ID/generation/base hash, byte ranges, exact
  expected text, replacement, and rationale; selected hunks are diffed and
  preflighted across all affected documents before applying to dirty buffers
  as one undo group. Nothing is saved automatically. Networking/credential
  lookup are confined to `folio-assistant-host`; fake-provider tests cover
  streaming, edit proposals, auth failure, malformed events/proposals,
  output limits, cancellation, stale/overlap/multi-file rejection, and
  secret non-disclosure. Helper benchmark during a hanging request:
  12,888 KiB RSS / 9,335 KiB PSS.
- Optional Phase 5.3-5.4 collaboration with `folio-collab-host` and
  self-hostable `folio-collab-relay`: explicitly shared text documents
  with multi-document mapping (the first shared document maps onto the
  current buffer on join; further documents stay unmapped until mapped
  to new tabs, and unmapping is local only),
  owner/editor/viewer invites with expiry/max-use/revocation,
  XChaCha20-Poly1305 document/presence payloads, presence, reconnect,
  bounded offline queue, anti-entropy sync, room-key epoch rotation, room
  deletion, and a bounded run-based RGA CRDT. Plain ws:// is loopback-only;
  wss:// TLS is required for non-loopback binds. With `--data-dir`, rooms,
  invite hashes, encrypted updates, and metadata-only audit events persist
  in SQLite with retention pruning. Randomized convergence,
  partition/reconnect, viewer rejection, persistence/restart, expiry,
  max-use, revocation, rotation, deletion, retention, TLS, non-loopback
  refusal, and relay install/remove are tested. Helper benchmark while
  connected: 8,656 KiB RSS / 4,605 KiB PSS. Persistent relay benchmark:
  10,424 KiB RSS / 6,171 KiB PSS. UltraLite benchmark:
  22,012 KiB RSS / 17,105 KiB PSS with no libwebsockets/libsodium mapping.

## Known limits and remaining P0 work

- 1 MiB document limit.
- Packaging needs a project license, maintainer, complete notices, explicit
  dlopened X11 runtime dependencies, stale-binary protection, and clean-system
  install testing.
- ARM builds, real-hardware GUI interaction, and controlled benchmarks remain
  unverified.

## Not complete

Tree-sitter, ACP, full docking, graphical icon packs, caret-anchored LSP
popups, full workspace rename, editable hex, disk treemap, remote workspaces,
updater, full VS Code extension compatibility, assistant tools, and
hosted collaboration. Phase 5.5 review is in
`docs/PHASE5-5-OPTIONAL-EXTENSIONS-REVIEW.md`. Phase 5 design is in
`docs/PHASE5-ASSISTANT-COLLABORATION.md`; Phases 5.1-5.4 implement the
assistant read-only/edit-review slices and collaboration with a hardened
self-hostable relay. Automerge evaluation, hosted relay/OIDC, and assistant
tools remain later work.

See `docs/AUDIT.md` for the detailed P0 audit and `docs/UI-ROADMAP.md` for
the phased reference-UI plan. Phase 1 establishes the reference design tokens,
title bar, activity rail, sidebar minimum, command search, and status bar
geometry, plus `scripts/ui-benchmark.sh` for deterministic shell measurement.
Phase 2 aligns Explorer rows/header/root, editor tabs/breadcrumb, minimap
width, default two-space indentation, and the 1440x900 reference window.
Phase 3 aligns Search, Run/Terminal, Extensions, and Settings surfaces with
the same shell, including settings search and explicit extension trust state.
Phase 4 aligns Source Control, commit graph rows/search, author/time/ref
metadata, selected-commit state, and commit details with the Git reference.
