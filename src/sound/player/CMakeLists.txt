# 固定済みの外部ソースを、アプリ側の警告設定と分けてコンパイルする。
add_library(nk_stb_vorbis STATIC
    "${PROJECT_SOURCE_DIR}/third_party/stb/stb_vorbis.c"
)

target_include_directories(nk_stb_vorbis SYSTEM PUBLIC
    "${PROJECT_SOURCE_DIR}/third_party/stb"
)

target_compile_definitions(nk_stb_vorbis PUBLIC
    STB_VORBIS_NO_STDIO
    STB_VORBIS_NO_PUSHDATA_API
)

set_target_properties(nk_stb_vorbis PROPERTIES
    POSITION_INDEPENDENT_CODE ON
)

if(MSVC)
    target_compile_options(nk_stb_vorbis PRIVATE /W0)
else()
    target_compile_options(nk_stb_vorbis PRIVATE -w)
endif()

add_library(nk_sound_player STATIC sound_player.c sound_ogg.c)

target_include_directories(nk_sound_player PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nk_sound_player
    PUBLIC nk_sound SDL3::SDL3 nk_options
    PRIVATE nk_stb_vorbis
)
