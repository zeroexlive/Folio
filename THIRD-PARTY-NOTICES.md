# Third-party notices

Folio itself is licensed under the Apache License, Version 2.0 (see
`LICENSE` and `NOTICE`). This inventory does not grant rights in any
dependency; distributors must include the exact license texts for the
dependency versions they ship.

## Runtime and build dependencies

| Component | Used by | License family (verify exact shipped version) |
| --- | --- | --- |
| CUI v1.5.0 (pinned commit `f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3`) | GUI/UltraLite | See the CUI checkout `LICENSE`/`COPYING` file copied by packaging |
| SDL2 (private static UltraLite build) | UltraLite | zlib-style; see the SDL checkout `LICENSE.txt` copied by packaging |
| json-c | core/helpers/relay | MIT |
| SQLite | core/relay | Public domain |
| libarchive | core | BSD-style |
| libvterm (optional) | GUI terminal | MIT |
| libwebsockets (optional) | collaboration helper/relay | LGPL-2.1 with static-linking exception |
| libsodium (optional) | collaboration helper/relay | ISC |
| Git, clangd and other language servers, Node.js (optional external tools) | editor features/extensions | Their own licenses; not bundled |

System packages normally provide their own copyright files under
`/usr/share/doc/<package>/copyright` on Debian/Ubuntu. The Debian package
script copies SDL/CUI license files from the exact private checkouts and
fails if they are missing. It does not substitute this inventory for those
texts.

## Assets and references

- Folio icon artwork under `packaging/` and design references under
  `design-references/` are covered by the project license unless a file
  states otherwise.
- Built-in theme names marked "inspired" are Folio-authored color values,
  not bundled upstream theme files.
