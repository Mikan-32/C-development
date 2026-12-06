add_library(nk_common INTERFACE)

target_include_directories(nk_common
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(nk_common
    INTERFACE
        nk_options
)

if(ANDROID OR NK_BUILD_PC_UI)
    add_library(nk_events STATIC
        nk_events.c
        nk_events.h
    )
    target_include_directories(nk_events
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}
    )
    target_link_libraries(nk_events
        PUBLIC
            nk_common
            SDL3::SDL3
        PRIVATE
            nk_options
    )
endif()
