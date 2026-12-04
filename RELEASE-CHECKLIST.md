# Folio 2.5.4 development checklist

- [x] Core-only ASan/UBSan build and tests
- [x] Normal SDL2/CUI GUI build, tests, and Xvfb smoke test
- [x] UltraLite private SDL build, tests, Xvfb smoke test, and library check
- [x] Production Explorer filesystem tests
- [x] CI jobs for core sanitizers, normal GUI, and UltraLite
- [x] `clangd_integration` in the local verification environment
- [ ] Interactive GUI testing on real hardware
- [x] libvterm integration test (screen/color/resize/alt-screen/keyboard)
- [x] Session/dirty-buffer recovery redesign
- [x] ARM64/ARMv7 cross-build + qemu tests (see `docs/ARM.md`)
- [ ] ARM benchmarks and real-hardware testing
- [x] Project license (Apache-2.0)
- [x] Maintainer/contact path (Lucas / zeroexlive; see `SECURITY.md`)
- [x] DESTDIR install/upgrade/remove test with installed-binary Xvfb launch
- [x] .deb build + install/launch/remove test (Ubuntu 24.04, dpkg-registered deps)
- [x] Third-party notices inventory; packaging refuses stale binaries/missing SDL/CUI licenses
- [x] Parser fuzz-smoke and theme contrast tests
- [ ] Remaining P0 work in `docs/AUDIT.md`

Not a stable release. CUI, SDL, and system dependencies are external.
