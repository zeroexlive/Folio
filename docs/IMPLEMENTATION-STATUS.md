# Folio 2.5.4 implementation status

Date: 2026-12-04

Folio 2.5.4 is a development snapshot, not a stable release. Phase 6 hardening added third-party notices, stale-binary/license packaging checks, install/upgrade/remove testing, parser fuzz-smoke, and theme contrast tests; coverage-guided libFuzzer
targets and real clangd integration were verified on 2026-12-04;
aarch64/armv7 cross-builds pass under qemu-user
(`docs/ARM.md`); real-hardware gates remain open. Folio is
Apache-2.0 licensed (see `LICENSE`). Feature names in
the UI are not proof of completeness; this document distinguishes tested core
behavior from GUI integration that has only been smoke-tested.

## Verified

- Coverage-guided libFuzzer targets for the helper, collaboration
  batch/presence/base64 parsers (`docs/FUZZING.md`), each run 15 seconds
  under ASan/UBSan on 2026-12-04 with no crashes after fixing the defect
  below. Fuzzing found and fixed a length-ignoring presence JSON parse
  (heap-buffer-overflow on non-NUL-terminated input).
- GUI and ASan/UBSan builds passed 24/24 tests; UltraLite passed 21/21
  (helper integration excluded), measured 21,912 KiB RSS / 14,764 KiB PSS
  in the Xvfb benchmark, with no libwebsockets/libsodium mapping.
- Real `clangd` 20.1.2 integration passed on 2026-12-04 (initialize,
  definition, hover, completion, semantic tokens, diagnostics,
  multi-document sync, buffer growth). It exposed and fixed an LSP
  `Content-Length` validation bug that rejected every server message.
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
- Packaging needs a maintainer/contact path, complete notices, explicit
  dlopened X11 runtime dependencies, stale-binary protection, and clean-system
  install testing.
- Real ARM hardware, glibc ARM distribution builds, real-hardware GUI
  interaction, and controlled benchmarks remain unverified.

## Not complete

Tree-sitter, full docking, graphical icon packs, caret-anchored LSP
popups, full workspace rename, editable hex, disk treemap, remote workspaces,
updater, full VS Code extension compatibility, and
hosted collaboration. Phase 5.5 review is in
`docs/PHASE5-5-OPTIONAL-EXTENSIONS-REVIEW.md`. Phase 5 design is in
`docs/PHASE5-COLLABORATION.md`; Phases 5.3-5.4 implement collaboration
with a hardened self-hostable relay. Automerge evaluation and hosted
relay/OIDC remain later work.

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
