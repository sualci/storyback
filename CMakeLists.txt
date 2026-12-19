cmake_minimum_required(VERSION 3.21)
project(storyback C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

if(NOT CMAKE_CROSSCOMPILING)
  message(FATAL_ERROR
    "StoryBack must be cross-compiled with the B300 SDK toolchain. "
    "Set CMAKE_TOOLCHAIN_FILE to <SDK-B300>/share/cmake/arm_conf.cmake. "
    "Host tests live in tests/epub (tools/test-epub.sh).")
endif()

set(PBR_ROOT ${CMAKE_CURRENT_LIST_DIR})
set(PBR_WARNINGS -Wall -Wextra)

add_library(pbr_miniz STATIC third_party/miniz/miniz.c)
target_compile_definitions(pbr_miniz PRIVATE MINIZ_NO_ARCHIVE_WRITING_APIS MINIZ_NO_TIME)

include(cmake/pbr_libs.cmake)

# --- SQLite and libcurl from the B300 SDK sysroot (the firmware ships both) ---
set(PB_SDK_HINTS)
if(DEFINED ENV{SDK_BASE})
  set(PB_SDK_SYSROOT "$ENV{SDK_BASE}/usr/arm-obreey-linux-gnueabi/sysroot")
  list(APPEND PB_SDK_HINTS "${PB_SDK_SYSROOT}/usr" "${PB_SDK_SYSROOT}/usr/local")
endif()

# First the toolchain's own search (sysroot via CMAKE_FIND_ROOT_PATH), then the
# explicit SDK paths without re-rooting. Results are cached, so the second call
# is a no-op when the first one succeeded.
macro(pb_find_sdk_lib prefix header lib)
  find_path(${prefix}_INCLUDE_DIR ${header})
  find_library(${prefix}_LIBRARY ${lib})
  find_path(${prefix}_INCLUDE_DIR ${header} HINTS ${PB_SDK_HINTS} PATH_SUFFIXES include
            NO_CMAKE_FIND_ROOT_PATH)
  find_library(${prefix}_LIBRARY ${lib} HINTS ${PB_SDK_HINTS} PATH_SUFFIXES lib
               NO_CMAKE_FIND_ROOT_PATH)
  if(NOT ${prefix}_INCLUDE_DIR OR NOT ${prefix}_LIBRARY)
    message(FATAL_ERROR
      "${header} / lib${lib} not found in the B300 SDK sysroot "
      "(include: ${${prefix}_INCLUDE_DIR}, lib: ${${prefix}_LIBRARY}). "
      "Set ${prefix}_INCLUDE_DIR and ${prefix}_LIBRARY explicitly.")
  endif()
  message(STATUS "${lib}: ${${prefix}_INCLUDE_DIR} / ${${prefix}_LIBRARY}")
endmacro()

pb_find_sdk_lib(PB_SQLITE sqlite3.h sqlite3)
pb_find_sdk_lib(PB_CURL curl/curl.h curl)

pbr_add_recap_core(${PB_SQLITE_INCLUDE_DIR} ${PB_SQLITE_LIBRARY})

# --- tools/config.example.txt embedded in the app (written to config.txt the
# first time the user opens Menu > AI settings) ---
set(PBR_CONFIG_EXAMPLE ${CMAKE_CURRENT_LIST_DIR}/tools/config.example.txt)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PBR_CONFIG_EXAMPLE})
file(READ ${PBR_CONFIG_EXAMPLE} PBR_CONFIG_HEX HEX)
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," PBR_CONFIG_HEX "${PBR_CONFIG_HEX}")
file(WRITE ${CMAKE_BINARY_DIR}/generated/config_example.h
  "/* Generated from tools/config.example.txt by CMakeLists.txt - do not edit. */\n"
  "static const unsigned char storyback_config_example[] = {${PBR_CONFIG_HEX}};\n")

# --- the app ---
add_executable(StoryBackApp
  src/main/main.c
  src/ui/inkview/recap_screen.c
  src/ui/inkview/recap_list.c
  src/ui/inkview/recap_book.c
  src/ui/inkview/recap_layout.c
  src/ui/inkview/recap_actions.c
  src/ui/inkview/recap_menu.c
  src/ui/inkview/recap_update.c
  src/ai/pbr_http_curl.c
)
set_target_properties(StoryBackApp PROPERTIES
  OUTPUT_NAME "StoryBack.app"
  SUFFIX ""
)
target_include_directories(StoryBackApp SYSTEM PRIVATE ${PB_CURL_INCLUDE_DIR})
target_include_directories(StoryBackApp PRIVATE ${CMAKE_BINARY_DIR}/generated)
target_compile_definitions(StoryBackApp PRIVATE _DEFAULT_SOURCE)
target_compile_options(StoryBackApp PRIVATE ${PBR_WARNINGS})

# InkView / FreeType headers and libraries. arm_conf.cmake sets
# PB_INCLUDE_DIRECTORIES, FREETYPE_INCLUDE_DIRS and PB_LINK_DIRECTORIES with
# its fixed /BUILD/SDK-B300-6.8 paths; SDK_BASE adds the real SDK location
# (inkview.h lives in usr/local/include).
if(DEFINED PB_INCLUDE_DIRECTORIES)
  target_include_directories(StoryBackApp PRIVATE ${PB_INCLUDE_DIRECTORIES})
endif()
if(DEFINED FREETYPE_INCLUDE_DIRS)
  target_include_directories(StoryBackApp PRIVATE ${FREETYPE_INCLUDE_DIRS})
endif()
if(DEFINED PB_LINK_DIRECTORIES)
  target_link_directories(StoryBackApp PRIVATE ${PB_LINK_DIRECTORIES})
endif()
if(DEFINED PB_SDK_SYSROOT)
  target_include_directories(StoryBackApp PRIVATE
    "${PB_SDK_SYSROOT}/usr/local/include"
    "${PB_SDK_SYSROOT}/usr/include"
    "${PB_SDK_SYSROOT}/usr/include/freetype2"
    "${PB_SDK_SYSROOT}/usr/local/include/freetype2"
  )
  target_link_directories(StoryBackApp PRIVATE
    "${PB_SDK_SYSROOT}/usr/local/lib"
    "${PB_SDK_SYSROOT}/usr/lib"
  )
endif()

target_link_libraries(StoryBackApp PRIVATE
  pbr_recap_core
  pbr_common
  pbr_ai
  pbr_launcher
  pbr_update
  ${PB_CURL_LIBRARY}
  inkview
  freetype
  pthread
  m
  dl
)
