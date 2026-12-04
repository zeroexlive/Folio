# Folio 2.5.3 implementation status

Date: 2026-12-04

Folio 2.5.3 is a development snapshot, not a stable release. Feature names in
the UI are not proof of completeness; this document distinguishes tested core
behavior from GUI integration that has only been smoke-tested.

## Verified

- Core-only ASan/UBSan build: 14/14 tests passed, excluding optional
  `clangd_integration` when `clangd` is absent.
- Normal SDL2/CUI GUI build: compiled, 14/14 tests passed, Xvfb smoke test
  stayed running.
- UltraLite private static SDL2 build: compiled, 14/14 tests passed, Xvfb
  smoke test stayed running, no shared SDL/OpenGL/Mesa/LLVM mappings.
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
updater, full VS Code extension compatibility, assistant providers, and
real-time collaboration. Phase 5 has a design baseline in
`docs/PHASE5-ASSISTANT-COLLABORATION.md`. Phase 5.0 adds bounded helper IPC,
protocol schemas/fixtures, fake provider/relay tests, and dependency
decisions in `docs/PHASE5-DEPENDENCY-EVALUATION.md`; no assistant or
collaboration service is implemented yet.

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
