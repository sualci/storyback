# Libraries shared by the device build (CMakeLists.txt) and the host tests
# (tests/epub/CMakeLists.txt), so both always compile the same sources.
#
# Before include(), the caller defines:
#   PBR_ROOT      repository root
#   PBR_WARNINGS  compile options for our own code
#   pbr_miniz     target (the two builds configure it differently: the tests
#                 also need the ZIP writing API to create EPUB fixtures)

add_library(pbr_epub STATIC
  ${PBR_ROOT}/src/epub/pbr_xml.c
  ${PBR_ROOT}/src/epub/pbr_cfi.c
  ${PBR_ROOT}/src/epub/pbr_epub.c
)
target_link_libraries(pbr_epub PUBLIC pbr_miniz)
target_compile_options(pbr_epub PRIVATE ${PBR_WARNINGS})

# Shared code with a .c file (the rest of src/common is header-only).
add_library(pbr_common STATIC ${PBR_ROOT}/src/common/pbr_json.c ${PBR_ROOT}/src/common/pbr_i18n.c
            ${PBR_ROOT}/src/common/pbr_sha256.c)
target_include_directories(pbr_common PUBLIC ${PBR_ROOT}/src)
target_compile_options(pbr_common PRIVATE ${PBR_WARNINGS})

# AI providers: config, Gemini and OpenAI-compatible request/response, retries. No external
# dependency; the HTTPS transport (libcurl) is linked by the app only.
add_library(pbr_ai STATIC
  ${PBR_ROOT}/src/ai/pbr_ai.c
  ${PBR_ROOT}/src/ai/pbr_gemini.c
  ${PBR_ROOT}/src/ai/pbr_openai.c
)
target_link_libraries(pbr_ai PUBLIC pbr_common)
target_compile_options(pbr_ai PRIVATE ${PBR_WARNINGS})

# Registration in the firmware launcher (view.json: title and icon).
add_library(pbr_launcher STATIC ${PBR_ROOT}/src/app/pbr_launcher.c)
target_link_libraries(pbr_launcher PUBLIC pbr_common)
target_compile_definitions(pbr_launcher PRIVATE _DEFAULT_SOURCE)
target_compile_options(pbr_launcher PRIVATE ${PBR_WARNINGS})

# App updates: latest GitHub release, version compare, checked download of the
# release ZIP (miniz extracts the app) and install. HTTP transport and downloader are injected (libcurl in the app).
add_library(pbr_update STATIC ${PBR_ROOT}/src/app/pbr_update.c)
target_link_libraries(pbr_update PUBLIC pbr_ai pbr_common pbr_miniz)
target_compile_definitions(pbr_update PRIVATE _DEFAULT_SOURCE)
target_compile_options(pbr_update PRIVATE ${PBR_WARNINGS})

# Firmware position (explorer-3.db, read-only copy), session glue, the saved
# recaps and the recap job (position -> text -> AI, run in a worker thread by the
# app). `sqlite_include` may be empty when `sqlite_lib` is an imported target.
function(pbr_add_recap_core sqlite_include sqlite_lib)
  add_library(pbr_recap_core STATIC
    ${PBR_ROOT}/src/position/pbr_position_db.c
    ${PBR_ROOT}/src/app/pbr_recap_session.c
    ${PBR_ROOT}/src/app/pbr_recap_store.c
    ${PBR_ROOT}/src/app/pbr_recap_job.c
  )
  target_include_directories(pbr_recap_core PUBLIC ${PBR_ROOT}/src)
  if(sqlite_include)
    target_include_directories(pbr_recap_core SYSTEM PRIVATE ${sqlite_include})
  endif()
  target_compile_definitions(pbr_recap_core PRIVATE _DEFAULT_SOURCE)
  target_link_libraries(pbr_recap_core PUBLIC pbr_epub pbr_ai pbr_common ${sqlite_lib})
  target_compile_options(pbr_recap_core PRIVATE ${PBR_WARNINGS})
endfunction()
