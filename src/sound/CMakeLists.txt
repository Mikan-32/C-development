# ファイル不要のノイズ生成を、PC版とAndroid版の両方でビルドする。
add_library(nk_sound STATIC
    sound_noise.c
    sound_envelope.c
)

target_include_directories(nk_sound PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nk_sound PUBLIC nk_options)
