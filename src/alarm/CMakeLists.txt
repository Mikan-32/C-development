add_library(nk_alarm STATIC alarm.c alarm_state.c alarm_timer.c alarm_schedule.c alarm_settings.c alarm_next.c)
target_include_directories(nk_alarm PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(nk_alarm PUBLIC nk_options)
# スレッド間でアラームの通知を受け渡す処理。
target_sources(nk_alarm PRIVATE alarm_events.c)
# 停止・スヌーズ・期限切れを、実際の操作先へ接続する制御。
target_sources(nk_alarm PRIVATE alarm_control.c)
target_sources(nk_alarm PRIVATE alarm_calendar.c)
