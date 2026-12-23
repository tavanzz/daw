# The MP3 encoder: LAME's command-line program, built from its sources and shipped next to
# the app, which runs it (engine/io/Mp3Encoder). LAME is under the LGPL: nothing of the app
# links it, its licence travels with the app and its source archive with every release
# (docs/THIRD_PARTY.md).

include(FetchContent)

# Only its sources are wanted: its own build (autotools, MSVC makefiles) is not used.
FetchContent_Declare(lame
    URL https://downloads.sourceforge.net/project/lame/lame/4.1/lame-4.1.tar.gz
    URL_HASH SHA256=9e429838b6f7d222c1c8b13aba22adf51a3dbb5e85ef835a1a9dc3d17967bb11
    DOWNLOAD_DIR "${DAW_DEPENDENCY_CACHE_DIR}"
    DOWNLOAD_NAME lame-4.1.tar.gz
    SOURCE_SUBDIR no-cmake-project)
FetchContent_MakeAvailable(lame)

file(GLOB lame_library_sources "${lame_SOURCE_DIR}/libmp3lame/*.c")
set(lame_frontend_sources "")
foreach(name IN ITEMS lame_main main brhist console get_audio lametime parse timestatus)
    list(APPEND lame_frontend_sources "${lame_SOURCE_DIR}/frontend/${name}.c")
endforeach()

add_executable(daw_lame ${lame_library_sources} ${lame_frontend_sources})
set_target_properties(daw_lame PROPERTIES OUTPUT_NAME lame C_STANDARD 11 C_EXTENSIONS ON)
target_include_directories(daw_lame PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/lame"
    "${lame_SOURCE_DIR}/include"
    "${lame_SOURCE_DIR}/libmp3lame"
    "${lame_SOURCE_DIR}/frontend"
    "${lame_SOURCE_DIR}" "${lame_SOURCE_DIR}/mpglib")
target_compile_definitions(daw_lame PRIVATE HAVE_CONFIG_H)
# Third-party code: its warnings are its own.
target_compile_options(daw_lame PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)
if(UNIX AND NOT APPLE)
    target_link_libraries(daw_lame PRIVATE m)
endif()
