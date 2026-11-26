add_library(nk_analysis STATIC quality.c)

target_include_directories(nk_analysis
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(nk_analysis PUBLIC nk_data)
