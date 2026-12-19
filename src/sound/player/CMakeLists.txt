# SDL3が作られた後に、再生用のライブラリを追加する。
add_library(nk_sound_player STATIC sound_player.c)

target_include_directories(nk_sound_player PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nk_sound_player PUBLIC nk_sound SDL3::SDL3 nk_options)
