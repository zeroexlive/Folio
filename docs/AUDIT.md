# Folio P0 audit — 2.5.3 development snapshot

Date: 2026-12-04

This audit covers the imported Folio 2.5.3 snapshot. Folio is a development
snapshot, not a stable release. The repository still has no project license
file; a license must be chosen by the owner before public distribution.

## Verified in this environment

- Core-only build with AddressSanitizer and UndefinedBehaviorSanitizer:
  **14/14 tests passed**. This count includes the production Explorer
  filesystem, session recovery, and result-tag tests and excludes `clangd_integration`,
  because `clangd` is not installed here.
- Normal SDL2/CUI GUI build: compiled, **14/14 tests passed**, and stayed
  running in 1280×800 Xvfb smoke tests, including one restoring a dirty
  recovered buffer.
- UltraLite build with private static SDL 2.30.6 and patched CUI v1.5.0:
  compiled, **14/14 tests passed**, and stayed running in Xvfb.
- UltraLite Xvfb memory with `README.md` open after the P0 fixes:
  RSS 19,072 KiB, PSS 15,054 KiB, USS 12,328 KiB, anonymous 6,664 KiB,
  swap 0. No shared SDL/OpenGL/EGL/Mesa/Gallium/LLVM mappings were present.
- The earlier normal-profile Xvfb measurement was about 129 MiB PSS. The
  workloads were similar but not identical, so this is not a controlled
  benchmark.

## P0 fixes applied

1. **Explorer filesystem operations are production code now.**
   `explorer_fs.c/.h` is shared by `main.c` and
   `tests/test_explorer_fs.c`; the duplicated snapshot test was removed.
   Rename uses `renameat2(RENAME_NOREPLACE)` where available, duplicate
   preserves permission bits and timestamps on a best-effort basis, invalid
   names and final-component symlinks are rejected, and non-empty directory
   deletion still fails. After canonicalization, the parent directory is
   opened component-by-component with `O_NOFOLLOW` and every operation is
   dirfd-relative (`openat`/`mkdirat`/`unlinkat`/`renameat2`), so swapping a
   parent component for a symlink cannot redirect create, rename, duplicate,
   or delete.

2. **Save/load identity and stamp races were reduced.**
   Save destinations are canonicalized through their parent, hard-link and
   alias destinations are recognized as already-open files, external-change
   protection cannot be bypassed with `./file` or `dir/../file`, reads return
   the `fstat` of the descriptor actually read, and saves verify that the
   destination still matches the replacement file after rename.

3. **Atomic save preserves permission bits including setuid/setgid/sticky**
   and fsyncs the parent directory on a best-effort basis. Ownership, ACLs,
   xattrs, and hard-link identity are still not preserved.

4. **Job cancellation reaps the child.**
   `job_stop` kills the process group, waits for the leader, drains output,
   and closes the pipe. This prevents cancelled Git graph/detail jobs from
   leaving zombies and wedging later runs.

5. **LSP UTF-16 position conversion handles CRLF/CR and invalid UTF-8.**
   Overlong encodings, UTF-8-encoded surrogates, and values above U+10FFFF
   are treated as invalid single units instead of valid astral characters.

6. **Advanced-editor conflicts no longer silently discard text.**
   If another edit path changes a document while the advanced model has
   unsynced edits, the advanced text is preserved in the bulk-edit snapshot
   and the user is told. A real merge/conflict UI is still needed.

7. **Settings and keybindings are parsed with range-checked `strtol`.**
   Overflow tokens and trailing junk are rejected; duplicate or invalid
   keybindings from disk are ignored.

8. **Session and dirty-buffer recovery was redesigned.**
   The versioned FOLIO2 session stores stable document IDs, active document,
   cursor, language mode, dirty/untitled state, and file stamps. Dirty and
   untitled text is written to content-addressed recovery files under the
   XDG data directory with 0700 directory and 0600 file permissions, saved
   on shutdown and autosaved when changed every 10 seconds. Legacy FOLIO1
   sessions still load. Corrupt or incomplete recovery data is not
   overwritten, and starting with CLI arguments preserves a previous dirty
   session instead of replacing it. The old random `/tmp/folio-recovery-*`
   shutdown files are gone.

9. **Git panel results are generation/root tagged.**
   Status, branch, graph, and commit-detail jobs carry a generation and
   repository context. Refresh stops and clears superseded jobs, root
   changes restart the graph/panel for the new repository, and stale output
   is discarded instead of displayed as current.

10. **LSP responses are routed by request ID.**
    The single result slot was replaced with a bounded ID-keyed queue, so
    out-of-order and late timed-out responses cannot overwrite the current
    request. Duplicate responses, malformed JSON, trailing garbage, invalid
    headers/lengths, non-string methods, and responses without result/error
    are protocol failures instead of being silently consumed.

11. **Preview cancellation and budgets were added.**
    Hex, SQLite, archive, JSON, and disk previews share a cooperative
    control with cancellation, a 5-second deadline, and a 64 MiB archive
    decompressed-byte budget. Archive entries are skipped in counted chunks
    instead of unbounded `archive_read_data_skip`, SQLite's progress handler
    checks the same control, the worker/UI can cancel, and shutdown cancels
    before joining.

12. **Extension download/install trust checks were added.**
    Open VSX metadata, search, download URLs, and every redirect hop must
    stay on HTTPS `open-vsx.org` without credentials or a nonstandard port.
    VSIX extraction counts actual streamed bytes and every entry, rejects
    duplicates, encrypted entries, symlinks, and special files, limits the
    manifest, and publishes with `renameat2(RENAME_NOREPLACE)` where
    available instead of check-then-rename.

13. **Build and CI coverage was added.**
   CMake now has `FOLIO_SANITIZERS`, `FOLIO_WARNINGS`,
   `FOLIO_REQUIRE_CLANGD`, `FOLIO_OFFLINE`, test timeouts, and an UltraLite
   guard requiring the private SDL configuration. CUI FetchContent is pinned
   to the verified v1.5.0 commit. CI has separate core-sanitizer, normal GUI
   Xvfb, and UltraLite Xvfb jobs on Ubuntu 24.04.

## Remaining P0 work

1. **Packaging and release engineering.**
   Choose the project license and maintainer, fail packaging when third-party
   notices are missing, account for X11 libraries dynamically loaded by
   static SDL, prevent packaging stale binaries, and test install/launch/
   remove on a clean system. ARM builds and real-hardware GUI testing remain
   unverified.

2. **Architecture.**
   `main.c` still mixes workbench UI, application state, and actions. Continue
   extracting testable modules incrementally; do not rewrite the editor.

## Known product limits

- Documents are limited to 1 MiB.
- The classic CUI editor is the default; the advanced editor is experimental.
- Explorer rename/delete require affected tabs to be closed.
- Directory deletion is empty-directory only.
- Extension support is a small CommonJS API subset, not VS Code compatibility.
- Team workflow is Git-remote based; there is no live co-editing.
- UltraLite is X11/XWayland only and uses software rendering.
