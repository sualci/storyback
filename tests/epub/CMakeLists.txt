cmake_minimum_required(VERSION 3.16)
project(pbr_epub_tests C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

set(PBR_ROOT ${CMAKE_CURRENT_LIST_DIR}/../..)
set(ROOT ${PBR_ROOT})
if(MSVC)
  set(PBR_WARNINGS)
else()
  set(PBR_WARNINGS -Wall -Wextra -Wpedantic -Werror)
endif()

# Full miniz (with ZIP writing): the tests build their EPUB fixtures.
add_library(pbr_miniz STATIC ${ROOT}/third_party/miniz/miniz.c)
target_compile_definitions(pbr_miniz PRIVATE _POSIX_C_SOURCE=200809L)

# Same library definitions as the device build.
include(${ROOT}/cmake/pbr_libs.cmake)

enable_testing()

# EPUB analyzer.
add_executable(test_epub test_epub.c)
target_link_libraries(test_epub PRIVATE pbr_epub)
add_test(NAME epub COMMAND test_epub ${CMAKE_CURRENT_BINARY_DIR})

add_executable(pbr_cli pbr_cli.c)
target_link_libraries(pbr_cli PRIVATE pbr_epub)

# Smoke test of the read-only EPUB probe (a CLI for checking real EPUBs by hand).
add_executable(epub_probe ${ROOT}/src/tools/epub_probe.c ${ROOT}/src/tools/probe_core.c)
target_include_directories(epub_probe PRIVATE ${ROOT}/src)
target_link_libraries(epub_probe PRIVATE pbr_epub)
add_test(NAME epub_probe COMMAND epub_probe ${CMAKE_CURRENT_BINARY_DIR}/pbr_probe_sample.epub
         "pbr:/webkit?##epubcfi(/6/2!/4/4/1:5)" 100)
set_tests_properties(epub_probe PROPERTIES DEPENDS epub
  PASS_REGULAR_EXPRESSION "extract: ok.*Capitulo uno.*Alpha")

# AI provider (JSON, config, Gemini request/response, retries).
# No network: the HTTP transport is faked in the test.
add_executable(test_ai test_ai.c)
target_link_libraries(test_ai PRIVATE pbr_ai)
add_test(NAME ai COMMAND test_ai ${CMAKE_CURRENT_BINARY_DIR})

# UI texts in every language (complete, same printf conversions) and language selection.
add_executable(test_i18n test_i18n.c)
target_link_libraries(test_i18n PRIVATE pbr_common)
add_test(NAME i18n COMMAND test_i18n ${CMAKE_CURRENT_BINARY_DIR})

# Launcher registration (view.json title/icon) on synthetic config files.
add_executable(test_launcher test_launcher.c)
target_compile_definitions(test_launcher PRIVATE _DEFAULT_SOURCE)
target_link_libraries(test_launcher PRIVATE pbr_launcher)
add_test(NAME launcher COMMAND test_launcher ${CMAKE_CURRENT_BINARY_DIR})

# App updates: SHA-256, version compare, GitHub release parsing, checked
# install. Fake transport and downloader; files in a temporary folder.
add_executable(test_update test_update.c)
target_compile_definitions(test_update PRIVATE _DEFAULT_SOURCE)
target_link_libraries(test_update PRIVATE pbr_update)
add_test(NAME update COMMAND test_update ${CMAKE_CURRENT_BINARY_DIR})

# Optional: validation against real EPUBs (not stored in the repo). Slow.
#   cmake -DPBR_REAL_EPUBS=/path/to/dir ...
set(PBR_REAL_EPUBS "" CACHE PATH "Directory with real .epub files")
if(PBR_REAL_EPUBS)
  find_package(Python3 COMPONENTS Interpreter)
  file(GLOB REAL_EPUB_FILES ${PBR_REAL_EPUBS}/*.epub)
  if(Python3_FOUND AND REAL_EPUB_FILES)
    add_test(NAME real_epubs COMMAND ${Python3_EXECUTABLE} ${ROOT}/tools/validate_real_epubs.py $<TARGET_FILE:pbr_cli> ${REAL_EPUB_FILES})
  endif()
endif()

# Firmware position lookup + session glue + saved recaps (needs SQLite).
# Without libsqlite3-dev, point SQLite3_INCLUDE_DIR at a folder that contains
# only sqlite3.h (never the whole ARM sysroot include dir: its libc headers
# would break the host build) and SQLite3_LIBRARY at libsqlite3.so.0.
find_package(SQLite3)
if(SQLite3_FOUND)
  pbr_add_recap_core("" SQLite::SQLite3)

  add_executable(test_recap test_recap.c)
  target_compile_definitions(test_recap PRIVATE _DEFAULT_SOURCE)
  target_link_libraries(test_recap PRIVATE pbr_recap_core)
  add_test(NAME recap COMMAND test_recap ${CMAKE_CURRENT_BINARY_DIR})

  # Same pipeline as the device app, for checking real database snapshots on a PC.
  add_executable(recap_probe ${ROOT}/src/tools/recap_probe.c)
  target_compile_definitions(recap_probe PRIVATE _DEFAULT_SOURCE)
  target_link_libraries(recap_probe PRIVATE pbr_recap_core)
else()
  message(WARNING "SQLite3 development files not found: Phase 4 tests are skipped. "
                  "Install them with: sudo apt install libsqlite3-dev")
endif()
