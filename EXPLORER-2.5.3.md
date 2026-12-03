# Folio 2.5.3 — Explorer and Settings

- Explorer row context menus: create file/folder, rename, duplicate regular
  file, and confirmed permanent delete. New files are created on disk;
  directory deletion is empty-only. Rename/delete require closing affected
  tabs. Duplicate copies saved disk bytes, not unsaved editor text, and
  preserves permission bits. Existing destinations are refused; rename uses
  `renameat2(RENAME_NOREPLACE)` where available.
- Explorer filesystem operations live in `explorer_fs.c/.h`, shared by the
  GUI and `tests/test_explorer_fs.c`. Final-component symlinks and invalid
  names are rejected. After canonicalization, operations are anchored to a
  dirfd opened component-by-component with `O_NOFOLLOW`, so parent-directory
  symlink swaps cannot redirect them.
- Explorer toolbar has create file/folder, open, and refresh actions. Context
  menus and workbench controls use CUI glyphs; colored code/document/JSON
  icons are built-in, not complete language-specific SVG icons.
- Settings workspace: appearance/theme, font sizes, editor settings, and 11
  configurable global shortcuts with duplicate checks and persistence. Some
  command-palette labels and editor-internal shortcuts remain fixed.
  Font-family selection is not implemented.
- No new runtime or dependency. VS Code compatibility remains a small
  CommonJS API subset.

Verification on 2026-12-04: core sanitizer, normal GUI, and UltraLite builds
each passed 14/14 tests, excluding optional `clangd_integration` locally.
Both GUI profiles passed Xvfb smoke tests; interactive visual testing still
needs real-hardware verification.
