add_library(nk_automode STATIC
    automode.c
    automode.h
)
target_include_directories(nk_automode PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nk_automode
    PUBLIC nk_curtain nk_common
    PRIVATE nk_data SDL3::SDL3 nk_options
)
