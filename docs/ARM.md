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
target architecture. The UltraLite private-SDL build additionally
needs the X11 development packages (`xorgproto`, `libx11-dev`,
`libxext-dev`, `libxcursor-dev`, `libxi-dev`, `libxfixes-dev`,
`libxrandr-dev`, `libxrender-dev`, `libxss-dev`); without them SDL
silently builds with X11 video disabled.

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

## glibc (Debian arm64)

`cmake/toolchains/zig-aarch64-gnu.cmake` targets `aarch64-linux-gnu.2.36`
against a Debian bookworm arm64 sysroot (the same `-dev` packages as
above, Debian names: `libc6-dev`, `libjson-c-dev`, `libsqlite3-dev`,
`libarchive-dev`, `libsdl2-dev`, `libvterm-dev`, `libwebsockets-dev`,
`libsodium-dev`, `libssl-dev`). Debian multiarch needs
`PKG_CONFIG_LIBDIR=$FOLIO_SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig:...`
and `-DSDL2_DIR=$FOLIO_SYSROOT/usr/lib/aarch64-linux-gnu/cmake/SDL2`.
The qemu wrapper runs `lib/ld-linux-aarch64.so.1` with a library path
covering `usr/lib/aarch64-linux-gnu` (plus its `pulseaudio` subdir for
SDL's PulseAudio driver); set `LIBGL_DRIVERS_PATH` to the sysroot
`usr/lib/aarch64-linux-gnu/dri` for the GUI under Xvfb.

Verified 2026-12-04: full GUI build, 22/22 CTest under qemu (install
tests excluded), GUI stays up under Xvfb.

## UltraLite ARM64

The private static SDL profile also cross-builds: build SDL2 static
with the same zig toolchain and UltraLite options from
`scripts/build-ultralite.sh`, install it to a prefix, then configure
Folio with `-DFOLIO_ULTRALITE=ON -DFOLIO_ULTRALITE_PRIVATE_SDL=ON
-DSDL2_DIR=<prefix>/lib/cmake/SDL2 -DFOLIO_CUI_DIR=<cui-lite>`.
Verified 2026-12-04: aarch64 UltraLite builds, 20/20 CTest under qemu
(install test excluded), no shared SDL/OpenGL/Mesa NEEDED entries, GUI
stays up under Xvfb.

Still open: real ARM hardware and ARM performance/memory
measurements.
