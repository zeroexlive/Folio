# Cross-compile with zig cc against an Debian arm64 (glibc) sysroot.
# Set FOLIO_ZIG and FOLIO_SYSROOT in the environment; optionally set
# FOLIO_EMULATOR to a qemu-user wrapper script to run tests under
# emulation (see docs/ARM.md; plain `qemu -L sysroot` path translation
# breaks dirfd-relative filesystem tests).
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)
set(CMAKE_C_COMPILER "$ENV{FOLIO_ZIG}" cc -target aarch64-linux-gnu.2.36)
# PIE avoids copy relocations (musl does not update the copied `environ`,
# which pty_session.c reads; non-PIE binaries segfault at startup).
set(CMAKE_C_FLAGS_INIT "-fPIE -isystem $ENV{FOLIO_SYSROOT}/usr/include/aarch64-linux-gnu")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-pie")
set(CMAKE_SYSROOT "$ENV{FOLIO_SYSROOT}")
set(CMAKE_FIND_ROOT_PATH "$ENV{FOLIO_SYSROOT}")
set(CMAKE_PREFIX_PATH "$ENV{FOLIO_SYSROOT}/usr"
                      "$ENV{FOLIO_SYSROOT}/usr/lib/aarch64-linux-gnu")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
# pkg-config must be the host binary; PKG_CONFIG_SYSROOT_DIR and
# PKG_CONFIG_LIBDIR point it at the target sysroot.
find_program(PKG_CONFIG_EXECUTABLE pkg-config NO_CMAKE_FIND_ROOT_PATH NO_CMAKE_PATH)
# Host Python drives the test harness; target binaries run via
# FOLIO_EMULATOR (qemu-user) when set.
find_program(Python3_EXECUTABLE python3 NO_CMAKE_FIND_ROOT_PATH NO_CMAKE_PATH)
if(DEFINED ENV{FOLIO_EMULATOR})
  set(CMAKE_CROSSCOMPILING_EMULATOR "$ENV{FOLIO_EMULATOR}")
endif()
