# ARM cross-builds

Folio cross-compiles for 64-bit ARM (`aarch64`) and 32-bit ARMv7
hard-float (`armv7`) with `zig cc` against Alpine Linux musl sysroots.
Verified 2026-12-04 with zig 0.17.1, Alpine v3.21 sysroots, and
qemu-user-static 7.2.0. This is emulation evidence, not real-hardware,
glibc-distribution, or performance evidence.

## Sysroot

The sysroot needs the development packages for Folio's dependencies:
`json-c-dev`, `sqlite-dev`, `libarchive-dev`, `sdl2-dev`,
`libvterm-dev`, `libwebsockets-dev`, `libsodium-dev`, `openssl-dev`
(libarchive's pkg-config file requires libcrypto), `musl-dev`, and
`linux-headers`, plus their runtime dependencies, extracted for the
target architecture.

## Build

```sh
export FOLIO_ZIG=/path/to/zig
export FOLIO_SYSROOT=/path/to/sysroot-aarch64
export PKG_CONFIG_SYSROOT_DIR=$FOLIO_SYSROOT
export PKG_CONFIG_LIBDIR=$FOLIO_SYSROOT/usr/lib/pkgconfig:$FOLIO_SYSROOT/usr/share/pkgconfig

cmake -S . -B build-arm64 \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/zig-aarch64.cmake \
  -DCMAKE_BUILD_TYPE=Release \
  -DFOLIO_COLLAB_HOST=ON \
  -DFOLIO_CUI_DIR=/path/to/cui-1.5.0
cmake --build build-arm64 -j4
```

Use `cmake/toolchains/zig-armv7.cmake` and an `armv7` sysroot for
32-bit ARM. The toolchain files force PIE (`-fPIE`/`-pie`): with musl,
a non-PIE binary gets a copy relocation for `environ` that the dynamic
linker never updates, and `pty_session.c` segfaults reading it.

## Tests under qemu-user

Plain `qemu-aarch64 -L <sysroot>` path translation breaks
dirfd-relative filesystem tests (absolute paths resolve inside the
sysroot while relative opens do not). Run the guest dynamic linker
explicitly instead, through a wrapper script:

```sh
#!/bin/sh
# qemu-arm64-wrapper.sh
exec qemu-aarch64-static /path/to/sysroot-aarch64/lib/ld-musl-aarch64.so.1 \
  --library-path /path/to/sysroot-aarch64/usr/lib:/path/to/sysroot-aarch64/lib \
  "$@"
```

For armv7 use `qemu-arm-static` and `lib/ld-musl-armhf.so.1`. Set
`FOLIO_EMULATOR` to the wrapper before configuring so CTest runs test
binaries through it. The Python collaboration tests execute
`folio-collab-host`/`folio-collab-relay` directly, so in the build
tree rename those binaries to `<name>.real` and put a small shell
script at `<name>` that execs the wrapper on the real binary.

## Results (2026-12-04)

- aarch64: core + collaboration host/relay and the full CUI/SDL2 GUI
  build; 21/21 CTest tests pass under qemu (the two DESTDIR install
  tests excluded); the GUI launches and stays up under Xvfb.
- armv7: full GUI build; 21/21 CTest tests pass under qemu (install
  tests excluded); the GUI launches and stays up under Xvfb.

Still open: real ARM hardware, a glibc distribution build, ARM
performance/memory measurements, and UltraLite private-SDL ARM build.
