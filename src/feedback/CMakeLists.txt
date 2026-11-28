add_library(nk_feedback STATIC
    templates.c
    rules.c
    selection.c
    render.c
    advice.c
    observations.c
)
target_include_directories(nk_feedback PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nk_feedback PUBLIC nk_options nk_analysis)
