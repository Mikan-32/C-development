add_library(nk_analysis STATIC
    quality.c
    stage.c
    metrics.c
    confidence.c
    score.c
    audio_metrics.c
)

target_include_directories(nk_analysis
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(nk_analysis PUBLIC nk_data)

if(UNIX)
    target_link_libraries(nk_analysis PUBLIC m)
endif()
