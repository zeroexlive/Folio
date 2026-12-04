cmake_minimum_required(VERSION 3.16)
project(folio VERSION 2.5.4 LANGUAGES C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(FOLIO_CORE_ONLY "Build the testable core without GUI" OFF)
option(FOLIO_ULTRALITE "Private SDL2 CPU-only profile" OFF)
option(FOLIO_ULTRALITE_PRIVATE_SDL
       "Confirm that SDL2_DIR points to the private UltraLite SDL build" OFF)
option(FOLIO_SANITIZERS "Build Folio targets with ASan and UBSan" OFF)
option(FOLIO_WARNINGS "Enable compiler warnings for Folio-owned targets" ON)
option(FOLIO_REQUIRE_CLANGD "Fail configuration when clangd is unavailable" OFF)
option(FOLIO_FUZZERS "Build libFuzzer coverage-guided parser fuzz targets (Clang only)" OFF)
option(FOLIO_OFFLINE "Fail instead of downloading dependencies" OFF)
option(FOLIO_ASSISTANT_HOST "Build optional read-only assistant helper" OFF)
option(FOLIO_ASSISTANT_SECRET_SERVICE
       "Use Secret Service credential references in assistant helper" ON)
option(FOLIO_COLLAB_HOST
       "Build optional collaboration helper and self-hostable relay" OFF)
option(BUILD_TESTING "Build Folio tests" ON)

set(FOLIO_CUI_DIR "" CACHE PATH "Local checkout of CUI v1.5.0")
set(CUI_PLATFORM "sdl2" CACHE STRING "CUI window backend")

if(FOLIO_ULTRALITE AND NOT FOLIO_ULTRALITE_PRIVATE_SDL)
  message(FATAL_ERROR
    "FOLIO_ULTRALITE requires the private static SDL build. "
    "Use scripts/build-ultralite.sh, which sets "
    "FOLIO_ULTRALITE_PRIVATE_SDL=ON and SDL2_DIR.")
endif()

find_package(Threads REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(JSONC REQUIRED IMPORTED_TARGET json-c)
pkg_check_modules(SQLITE REQUIRED IMPORTED_TARGET sqlite3)
pkg_check_modules(ARCHIVE REQUIRED IMPORTED_TARGET libarchive)
pkg_check_modules(VTERM QUIET IMPORTED_TARGET vterm)
find_library(UTIL_LIBRARY util)

function(folio_target_defaults target)
  if(FOLIO_WARNINGS AND CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE -Wall -Wextra)
  endif()
  if(FOLIO_SANITIZERS)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
      message(FATAL_ERROR "FOLIO_SANITIZERS requires GCC or Clang")
    endif()
    target_compile_options(${target} PRIVATE
      -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE -fsanitize=address,undefined)
  endif()
endfunction()

set(FOLIO_CORE_SOURCES
  core.c
  editing.c
  theme.c
  lsp.c
  workspace.c
  tools_extra.c
  preview_worker.c
  piece.c
  lsp_edit.c
  pty_session.c
  advanced.c
  syntax.c
  icon_theme.c
  semantic.c
  git_graph.c
  explorer_fs.c
  session_store.c
  result_tag.c
  helper_protocol.c
  assistant.c
  assistant_client.c
  collab_crdt.c
  collab_wire.c
  collab_client.c
)
add_library(folio-core STATIC ${FOLIO_CORE_SOURCES})
folio_target_defaults(folio-core)
target_link_libraries(folio-core PUBLIC
  PkgConfig::JSONC
  Threads::Threads
  PkgConfig::SQLITE
  PkgConfig::ARCHIVE
)
if(UTIL_LIBRARY)
  target_link_libraries(folio-core PUBLIC ${UTIL_LIBRARY})
endif()

if(FOLIO_FUZZERS)
  if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR
      "FOLIO_FUZZERS requires Clang with libFuzzer "
      "(configure with -DCMAKE_C_COMPILER=clang)")
  endif()
  # Instrument a separate copy of the core so normal targets in the same
  # build tree are not coverage-instrumented.
  add_library(folio-core-fuzz STATIC ${FOLIO_CORE_SOURCES})
  target_compile_options(folio-core-fuzz PRIVATE
    -Wall -Wextra
    -fsanitize=fuzzer-no-link,address,undefined
    -fno-omit-frame-pointer)
  target_link_libraries(folio-core-fuzz PUBLIC
    PkgConfig::JSONC
    Threads::Threads
    PkgConfig::SQLITE
    PkgConfig::ARCHIVE
  )
  if(UTIL_LIBRARY)
    target_link_libraries(folio-core-fuzz PUBLIC ${UTIL_LIBRARY})
  endif()
  function(folio_add_fuzzer target selector)
    add_executable(${target} tests/fuzz/fuzz_parsers.c)
    target_compile_definitions(${target} PRIVATE
      FOLIO_FUZZ_TARGET=${selector})
    target_compile_options(${target} PRIVATE
      -Wall -Wextra
      -fsanitize=fuzzer-no-link,address,undefined
      -fno-omit-frame-pointer)
    target_link_options(${target} PRIVATE
      -fsanitize=fuzzer,address,undefined)
    target_link_libraries(${target} PRIVATE folio-core-fuzz)
  endfunction()
  folio_add_fuzzer(folio-fuzz-helper 1)
  folio_add_fuzzer(folio-fuzz-collab-batch 2)
  folio_add_fuzzer(folio-fuzz-collab-presence 3)
  folio_add_fuzzer(folio-fuzz-assistant-proposal 4)
  folio_add_fuzzer(folio-fuzz-assistant-sse 5)
endif()

if(FOLIO_ASSISTANT_HOST)
  pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
  add_executable(folio-assistant-host
    assistant_host.c
    assistant.c
    helper_protocol.c
    core.c
  )
  folio_target_defaults(folio-assistant-host)
  target_link_libraries(folio-assistant-host PRIVATE
    PkgConfig::JSONC
    PkgConfig::CURL
    Threads::Threads
  )
  if(FOLIO_ASSISTANT_SECRET_SERVICE)
    pkg_check_modules(LIBSECRET QUIET IMPORTED_TARGET libsecret-1)
    if(LIBSECRET_FOUND)
      target_compile_definitions(folio-assistant-host PRIVATE
        FOLIO_HAVE_LIBSECRET=1)
      target_link_libraries(folio-assistant-host PRIVATE
        PkgConfig::LIBSECRET)
    else()
      message(WARNING
        "libsecret-1 not found: Secret Service credential references "
        "will be unavailable in folio-assistant-host")
    endif()
  endif()
  include(GNUInstallDirs)
  install(TARGETS folio-assistant-host
          RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/folio)
endif()

if(FOLIO_COLLAB_HOST)
  pkg_check_modules(LIBWEBSOCKETS REQUIRED IMPORTED_TARGET libwebsockets)
  pkg_check_modules(LIBSODIUM REQUIRED IMPORTED_TARGET libsodium)
  add_executable(folio-collab-host
    collab_host.c
    collab_crdt.c
    collab_wire.c
    helper_protocol.c
    core.c
  )
  folio_target_defaults(folio-collab-host)
  target_link_libraries(folio-collab-host PRIVATE
    PkgConfig::JSONC
    PkgConfig::LIBWEBSOCKETS
    PkgConfig::LIBSODIUM
    Threads::Threads
  )
  add_executable(folio-collab-relay
    collab_relay.c
    collab_crdt.c
    collab_wire.c
  )
  folio_target_defaults(folio-collab-relay)
  target_link_libraries(folio-collab-relay PRIVATE
    PkgConfig::JSONC
    PkgConfig::LIBWEBSOCKETS
    PkgConfig::LIBSODIUM
    PkgConfig::SQLITE
    Threads::Threads
  )
  include(GNUInstallDirs)
  install(TARGETS folio-collab-host
          RUNTIME DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/folio
          COMPONENT relay)
  install(TARGETS folio-collab-relay
          RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
          COMPONENT relay)
  install(FILES packaging/folio-collab-relay.service
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/systemd/system
          COMPONENT relay)
  install(FILES packaging/folio-collab.sysusers
          DESTINATION ${CMAKE_INSTALL_LIBDIR}/sysusers.d
          RENAME folio-collab.conf
          COMPONENT relay)
  install(FILES docs/RELAY.md
          DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/folio
          COMPONENT relay)
endif()

include(GNUInstallDirs)
install(FILES THIRD-PARTY-NOTICES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/folio)

if(NOT FOLIO_CORE_ONLY)
  if(FOLIO_CUI_DIR)
    add_subdirectory("${FOLIO_CUI_DIR}" "${CMAKE_BINARY_DIR}/cui")
  elseif(FOLIO_OFFLINE)
    message(FATAL_ERROR
      "FOLIO_OFFLINE=ON and FOLIO_CUI_DIR is not set; "
      "provide a local CUI v1.5.0 checkout instead of downloading it.")
  else()
    include(FetchContent)
    FetchContent_Declare(cui
      GIT_REPOSITORY https://github.com/yappologistic/CUI.git
      # v1.5.0, pinned to the exact commit verified for Folio 2.5.3+.
      GIT_TAG f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3
      GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(cui)
  endif()

  add_executable(folio main.c terminal_ui.c advanced_ui.c)
  folio_target_defaults(folio)
  if(FOLIO_ULTRALITE)
    target_compile_definitions(folio PRIVATE FOLIO_ULTRALITE=1)
  endif()
  if(VTERM_FOUND)
    target_compile_definitions(folio PRIVATE FOLIO_HAVE_VTERM=1)
    target_link_libraries(folio PRIVATE PkgConfig::VTERM)
  else()
    message(WARNING
      "libvterm not found: interactive PTY tab disabled; "
      "task console remains available")
  endif()

  add_executable(folio-probe probe.c)
  folio_target_defaults(folio-probe)
  target_link_libraries(folio-probe PRIVATE cui::cui)
  cui_app_target(folio-probe)

  target_link_libraries(folio PRIVATE cui::cui folio-core)
  cui_app_target(folio)

  include(GNUInstallDirs)
  install(TARGETS folio RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES folio.desktop
          DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES extensions/folio-ext.py extensions/ext_host.cjs
          DESTINATION ${CMAKE_INSTALL_DATADIR}/folio/extensions)
  foreach(size 32 48 64 128 256 512)
    install(FILES packaging/folio-${size}.png
            DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
            RENAME folio.png)
  endforeach()
endif()

if(BUILD_TESTING)
  enable_testing()

  function(folio_add_test target source test_name)
    add_executable(${target} ${source})
    folio_target_defaults(${target})
    target_link_libraries(${target} PRIVATE folio-core)
    # Keep assertions active in Release tests.
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${target} PRIVATE -UNDEBUG)
    endif()
    add_test(NAME ${test_name} COMMAND ${target})
    set_tests_properties(${test_name} PROPERTIES TIMEOUT 30)
  endfunction()

  folio_add_test(folio-core-test test_core.c core)
  folio_add_test(folio-edit-test test_editing.c editing)
  folio_add_test(folio-language-test test_theme_lsp.c theme_and_protocol)
  folio_add_test(folio-workspace-test test_workspace.c workspace)
  folio_add_test(folio-extra-test test_extra.c piece_and_preview)
  folio_add_test(folio-pty-test test_pty.c pty_shell)
  set_tests_properties(pty_shell PROPERTIES TIMEOUT 10)
  folio_add_test(folio-advanced-test test_advanced.c advanced_editing)
  folio_add_test(folio-new-test test_new.c icon_json_disk)
  folio_add_test(folio-semantic-test test_semantic.c semantic_tokens)
  folio_add_test(folio-graph-test test_graph.c git_graph)
  folio_add_test(folio-explorer-fs-test tests/test_explorer_fs.c explorer_filesystem)
  folio_add_test(folio-session-test tests/test_session_store.c session_recovery)
  folio_add_test(folio-result-tag-test tests/test_result_tag.c result_tag)
  folio_add_test(folio-helper-protocol-test tests/test_helper_protocol.c
                 helper_protocol)
  folio_add_test(folio-assistant-test tests/test_assistant.c assistant)
  folio_add_test(folio-collab-test tests/test_collab.c collaboration)
  folio_add_test(folio-fuzz-smoke-test tests/test_fuzz_smoke.c fuzz_smoke)
  folio_add_test(folio-accessibility-test tests/test_accessibility.c
                 accessibility_contrast)
  if(UNIX)
    target_link_libraries(folio-accessibility-test PRIVATE m)
  endif()
  find_package(Python3 COMPONENTS Interpreter QUIET)
  if(Python3_Interpreter_FOUND)
    add_test(NAME extension_manager
      COMMAND ${Python3_EXECUTABLE}
              ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_folio_ext.py)
    set_tests_properties(extension_manager PROPERTIES TIMEOUT 30)
    add_test(NAME phase5_protocol
      COMMAND ${Python3_EXECUTABLE}
              ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_phase5_protocol.py)
    set_tests_properties(phase5_protocol PROPERTIES TIMEOUT 30)
    if(FOLIO_COLLAB_HOST)
      add_test(NAME collaboration_host
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_collab_host.py
                $<TARGET_FILE:folio-collab-host>
                $<TARGET_FILE:folio-collab-relay>)
      set_tests_properties(collaboration_host PROPERTIES TIMEOUT 60)
      add_test(NAME collaboration_relay_hardening
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_collab_relay_hardening.py
                $<TARGET_FILE:folio-collab-host>
                $<TARGET_FILE:folio-collab-relay>)
      set_tests_properties(collaboration_relay_hardening
                           PROPERTIES TIMEOUT 120)
      add_test(NAME relay_install_remove
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test-relay-install.sh
                ${CMAKE_BINARY_DIR})
      set_tests_properties(relay_install_remove PROPERTIES TIMEOUT 120)
    endif()
    add_test(NAME install_upgrade_remove
      COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test-install-remove.sh
              ${CMAKE_BINARY_DIR})
    set_tests_properties(install_upgrade_remove PROPERTIES TIMEOUT 120)
    if(FOLIO_ASSISTANT_HOST)
      add_test(NAME assistant_host
        COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_assistant_host.py
                $<TARGET_FILE:folio-assistant-host>)
      set_tests_properties(assistant_host PROPERTIES TIMEOUT 30)
    endif()
  endif()

  find_program(FOLIO_CLANGD clangd)
  if(FOLIO_CLANGD)
    add_test(NAME clangd_integration
             COMMAND folio-language-test "${FOLIO_CLANGD}")
    set_tests_properties(clangd_integration PROPERTIES TIMEOUT 30)
  elseif(FOLIO_REQUIRE_CLANGD)
    message(FATAL_ERROR
      "FOLIO_REQUIRE_CLANGD=ON but clangd was not found in PATH")
  endif()
endif()
