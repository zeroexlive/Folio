# Folio UltraLite profile

UltraLite is the private static SDL2, X11, CPU-rendering profile of Folio
2.5.3. It shares the same native C core and editor features as the normal
build. Native Wayland is not included; use X11 or XWayland.

## Build on Ubuntu

```sh
./scripts/install-deps-lite-ubuntu.sh
JOBS=2 ./scripts/build-ultralite.sh
./build-lite/folio
```

The first build downloads SDL release-2.30.6 and CUI v1.5.0 unless local
sources are supplied with `FOLIO_SDL_DIR` and `FOLIO_CUI_DIR`. Checkouts with
Git metadata are verified against the pinned commits. Set
`FOLIO_OFFLINE=ON` to fail instead of downloading missing sources.

Private sources and the static SDL installation live in `.deps/`; the system
SDL installation is not replaced. The private CUI patch lowers the minimum
glyph atlas from 1024 to 512. Atlas growth and compaction remain, so the atlas
may grow back depending on glyph demand. Software rendering can be slower
than OpenGL.

The build script runs CTest and rejects shared SDL, OpenGL, EGL, Mesa,
Gallium, or LLVM dependencies in `ldd` output. CMake also rejects
`FOLIO_ULTRALITE=ON` unless the private SDL configuration is explicitly
confirmed by the build script.

## Verification

On 2026-12-04, UltraLite compiled, passed 14/14 tests, and stayed running in
a 1280×800 Xvfb smoke test with `README.md` open. Memory there was:

- RSS: 19,072 KiB
- PSS: 15,054 KiB
- USS: 12,328 KiB
- Anonymous: 6,664 KiB
- Swap: 0

No shared SDL/OpenGL/EGL/Mesa/Gallium/LLVM mappings were present. An earlier
run also showed no idle CPU ticks over five seconds. These are smoke-test
measurements, not controlled benchmarks. Compare normal and UltraLite builds
with identical window sizes, documents, LSP state, and other Folio instances
closed. Pass an explicit PID to `scripts/memory-report.sh` and
`scripts/memory-maps.sh` for recorded measurements.

ARM UltraLite builds remain unverified.
