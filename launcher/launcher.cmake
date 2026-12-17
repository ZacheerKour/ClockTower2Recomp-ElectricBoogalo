# Clock Tower II PC launcher (launcher/): our own code, MIT licensed.
# Built next to the game; finds the player's disc and starts the game with it.

set(_ct2_dir "${CMAKE_CURRENT_LIST_DIR}")
set(_ct2_gen "${CMAKE_CURRENT_BINARY_DIR}/ct2_launcher")
set(_ct2_fonts "${_ct2_dir}/fonts/Cinzel.ttf" "${_ct2_dir}/fonts/EBGaramond.ttf")
add_custom_command(
    OUTPUT "${_ct2_gen}/font_data.h"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${_ct2_gen}"
    COMMAND "${CMAKE_COMMAND}" "-DOUT=${_ct2_gen}/font_data.h"
            "-DCINZEL=${_ct2_dir}/fonts/Cinzel.ttf" "-DGARAMOND=${_ct2_dir}/fonts/EBGaramond.ttf"
            -P "${_ct2_dir}/cmake/embed_fonts.cmake"
    DEPENDS ${_ct2_fonts} "${_ct2_dir}/cmake/embed_fonts.cmake"
    COMMENT "Embedding the launcher fonts")

# Zip reading: the same miniz source libchdr pins, built here with its ZIP API
# (libchdr's own copy has it switched off). Linked before chdr-static, so this
# copy supplies every mz_* symbol.
set(_ct2_miniz "${chdr_SOURCE_DIR}/deps/miniz-3.1.1")
add_library(ct2_launcher_miniz STATIC "${_ct2_miniz}/miniz.c")
target_include_directories(ct2_launcher_miniz PUBLIC "${_ct2_miniz}")
target_compile_definitions(ct2_launcher_miniz PUBLIC MINIZ_NO_DEFLATE_APIS MINIZ_NO_TIME)
set_target_properties(ct2_launcher_miniz PROPERTIES POSITION_INDEPENDENT_CODE ON)

get_target_property(_ct2_game psx-runtime OUTPUT_NAME)
add_executable(ct2-launcher
    "${_ct2_dir}/src/main.cpp"
    "${_ct2_dir}/src/disc_scan.cpp"
    "${_ct2_dir}/src/movie_frame.cpp"
    "${_ct2_dir}/src/text.cpp"
    "${_ct2_dir}/src/textures.cpp"
    "${_ct2_gen}/font_data.h")
target_include_directories(ct2-launcher PRIVATE "${_ct2_gen}" "${_ct2_dir}/third_party")
target_compile_definitions(ct2-launcher PRIVATE "CT2_GAME_EXE=\"${_ct2_game}\"")
target_link_libraries(ct2-launcher PRIVATE ct2_launcher_miniz chdr-static SDL3::SDL3)
if(MINGW)
    # Match the game runtime: import only Windows system DLLs (no libc++/libunwind).
    target_link_options(ct2-launcher PRIVATE -static -static-libgcc -static-libstdc++)
endif()
set_target_properties(ct2-launcher PROPERTIES
    OUTPUT_NAME "ClockTower2"
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    WIN32_EXECUTABLE ON)
# The build scripts build the game target; the launcher comes with it.
add_dependencies(psx-runtime ct2-launcher)
# The fonts are built into the launcher, so their licences go next to it.
add_custom_command(TARGET ct2-launcher POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:ct2-launcher>/licenses"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_ct2_dir}/fonts/OFL-Cinzel.txt" "${_ct2_dir}/fonts/OFL-EBGaramond.txt"
            "$<TARGET_FILE_DIR:ct2-launcher>/licenses/")
