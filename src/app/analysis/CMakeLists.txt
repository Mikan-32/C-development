add_library(nk_app_analysis STATIC
    night_analysis.c
    feedback_inputs.c
    feedback_generate.c
    feedback_history.c
    analysis_job.c
    result_view.c
)
target_include_directories(nk_app_analysis PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nk_app_analysis PUBLIC nk_options nk_analysis nk_data nk_feedback)
