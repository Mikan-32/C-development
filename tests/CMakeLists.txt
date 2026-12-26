# 単体テスト（Unity）。PC 版だけでビルドする
add_library(nk_unity STATIC "${PROJECT_SOURCE_DIR}/third_party/Unity/src/unity.c")
target_include_directories(nk_unity SYSTEM PUBLIC "${PROJECT_SOURCE_DIR}/third_party/Unity/src")

if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_definitions(nk_unity PUBLIC UNITY_NORETURN=_Noreturn)
endif()
if(NK_BUILD_PC_UI)
# ui：すべての画面を、ウィンドウなしで作って描けるか（落ちないか）と、戻る先を確かめる
add_executable(test_ui_screens unit/ui/test_ui_screens.c)
target_link_libraries(test_ui_screens PRIVATE
    nk_ui
    nk_data
    nk_curtain
    nk_automode
    nk_unity
    nk_options
)
add_test(NAME ui.screens COMMAND test_ui_screens)

# ui：同意画面（ON-02）と権限画面（ON-03）の操作と表示
add_executable(test_ui_agreement unit/ui/test_ui_agreement.c)
target_link_libraries(test_ui_agreement PRIVATE nk_ui nk_data nk_unity nk_options)
add_test(NAME ui.agreement COMMAND test_ui_agreement)

# ui：例外処理（UX-7 全 24 状態・AI-2 理由コード・中断再開・電池・分析再実行・SDL_PushEvent）
add_executable(test_ui_exceptions unit/ui/test_ui_exceptions.c)
target_link_libraries(test_ui_exceptions PRIVATE
    nk_ui
    nk_data
    nk_curtain
    nk_events
    nk_analysis
    nk_unity
    nk_options
    SDL3::SDL3
)
add_test(NAME ui.exceptions COMMAND test_ui_exceptions)

endif()
# data：同意の保存・版の確認・取り消し
add_executable(test_data_consent unit/data/test_data_consent.c)
target_link_libraries(test_data_consent PRIVATE nk_data nk_unity nk_options)
add_test(NAME data.consent COMMAND test_data_consent)

# data：データベースのキーの確認と、睡眠記録の削除
add_executable(test_nk_db unit/data/test_nk_db.c)
target_link_libraries(test_nk_db PRIVATE nk_data nk_unity nk_options)
add_test(NAME data.db COMMAND test_nk_db)

# テストを作成し、必要なライブラリと接続して登録する。
function(nk_add_core_test target source test_name)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE nk_options nk_unity ${ARGN})
    add_test(NAME ${test_name} COMMAND ${target})
endfunction()

if(NK_BUILD_PC_UI)
    # Android用の描画・入力処理を、PC上で確かめる。
    nk_add_core_test(nk_android_lvgl_check unit/ui/test_android_lvgl.c
        platform.android_lvgl nk_ui SDL3::SDL3)
    target_sources(nk_android_lvgl_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c/android_lvgl.c")
    target_include_directories(nk_android_lvgl_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c")
    target_compile_definitions(nk_android_lvgl_check PRIVATE
        NK_ANDROID_UI_TEST_FONT="${PROJECT_SOURCE_DIR}/assets/fonts/NotoSansJP-Regular.ttf")
endif()
# Androidへの日時選択と予約の接続を、OS呼び出しを代行して確認する。
nk_add_core_test(nk_android_alarm_schedule_check unit/android_alarm_schedule_check.c
    platform.android_alarm_schedule nk_alarm nk_common)
target_sources(nk_android_alarm_schedule_check PRIVATE
    "${PROJECT_SOURCE_DIR}/platform/android/c/android_alarm_schedule.c")
target_include_directories(nk_android_alarm_schedule_check PRIVATE
    "${PROJECT_SOURCE_DIR}/platform/android/c")
nk_add_core_test(nk_sqlcipher_check unit/sqlcipher_check.c sqlcipher_check nk_data)
nk_add_core_test(nk_data_check unit/data_check.c data_encryption nk_data)
nk_add_core_test(nk_session_check unit/session_check.c session_consent nk_session)
nk_add_core_test(nk_session_unity_check unit/session_unity_check.c session_unity nk_session)
find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)

nk_add_core_test(test_curtain unit/test_curtain.c curtain.unit nk_curtain nk_curtain_api nk_data)
add_executable(nk_curtain_fake_server_probe unit/test_curtain_fake_server.c)
target_link_libraries(nk_curtain_fake_server_probe PRIVATE nk_options nk_curtain nk_curtain_api nk_data nk_events)
add_test(
    NAME curtain.fake_server
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/unit/run_fake_server_test.py"
            --probe $<TARGET_FILE:nk_curtain_fake_server_probe>
            --server "${PROJECT_SOURCE_DIR}/scripts/fake_switchbot_server.py"
)
set_tests_properties(curtain.fake_server PROPERTIES TIMEOUT 60)
nk_add_core_test(test_automode unit/test_automode.c automode.unit nk_automode nk_curtain nk_data)
nk_add_core_test(test_sensing_replay test_sensing_replay.c sensing_replay nk_replay)
set_tests_properties(sensing_replay PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
nk_add_core_test(nk_wav_reader_check unit/wav_reader_check.c wav_reader nk_replay)
nk_add_core_test(nk_accel_features_check unit/accel_features_check.c accel_features nk_sensing)
nk_add_core_test(nk_data_recovery_check unit/data_recovery_check.c data_recovery nk_data)
nk_add_core_test(nk_data_integration_check unit/data/test_data_integration.c data.integration nk_session)
nk_add_core_test(nk_saved_report_check unit/data/test_saved_report.c saved_report nk_data)
target_sources(nk_saved_report_check PRIVATE "${PROJECT_SOURCE_DIR}/platform/android/c/android_saved_report.c")
target_include_directories(nk_saved_report_check PRIVATE "${PROJECT_SOURCE_DIR}/platform/android/c")
if(UNIX)
    nk_add_core_test(nk_recording_consent_check unit/data/test_recording_consent.c recording.consent nk_session nk_sensing)
    target_sources(nk_recording_consent_check PRIVATE "${PROJECT_SOURCE_DIR}/platform/android/c/android_recording.c")
    target_include_directories(nk_recording_consent_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c"
        "${PROJECT_SOURCE_DIR}/third_party/SDL/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/support/android-recording")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/recording-consent")
    set_tests_properties(recording.consent PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/recording-consent")
endif()
option(NK_ENABLE_LOCAL_WAV_TESTS "Enable replay using a local private WAV recording" OFF)
if(NK_ENABLE_LOCAL_WAV_TESTS)
    nk_add_core_test(test_wav_sensing_replay test_wav_sensing_replay.c wav_sensing_replay nk_replay)
    set_tests_properties(wav_sensing_replay PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
endif()

nk_add_core_test(nk_analysis_quality_check unit/analysis_quality_check.c analysis.quality nk_analysis)
nk_add_core_test(nk_analysis_stage_check unit/analysis_stage_check.c analysis.stage nk_analysis)
nk_add_core_test(nk_analysis_metrics_check unit/analysis_metrics_check.c analysis.metrics nk_analysis)
nk_add_core_test(nk_analysis_confidence_check unit/analysis_confidence_check.c analysis.confidence nk_analysis)
nk_add_core_test(nk_analysis_score_check unit/analysis_score_check.c analysis.score nk_analysis)
nk_add_core_test(nk_analysis_audio_metrics_check unit/analysis_audio_metrics_check.c analysis.audio_metrics nk_analysis)
nk_add_core_test(nk_feedback_templates_check unit/feedback_templates_check.c feedback.templates nk_feedback)
nk_add_core_test(nk_feedback_rules_check unit/feedback_rules_check.c feedback.rules nk_feedback)
nk_add_core_test(nk_feedback_selection_check unit/feedback_selection_check.c feedback.selection nk_feedback)
nk_add_core_test(nk_feedback_render_check unit/feedback_render_check.c feedback.render nk_feedback)
nk_add_core_test(nk_feedback_advice_check unit/feedback_advice_check.c feedback.advice nk_feedback)
nk_add_core_test(nk_feedback_observations_check unit/feedback_observations_check.c feedback.observations nk_feedback)
nk_add_core_test(nk_analysis_schema_check unit/data/test_analysis_schema.c data.analysis_schema nk_data)
nk_add_core_test(nk_night_result_check unit/data/test_night_result.c data.night_result nk_data)
nk_add_core_test(nk_feedback_data_check unit/data/test_feedback.c data.feedback nk_data)
nk_add_core_test(nk_measurement_check unit/data/test_measurement.c data.measurement nk_analysis)
nk_add_core_test(nk_app_night_analysis_check unit/app_night_analysis_check.c app.night_analysis nk_app_analysis)
nk_add_core_test(nk_onset_history_check unit/data/test_onset_history.c data.onset_history nk_data)
nk_add_core_test(nk_night_history_check unit/data/test_night_history.c data.night_history nk_data)
nk_add_core_test(nk_app_feedback_inputs_check unit/app_feedback_inputs_check.c app.feedback_inputs nk_app_analysis)
nk_add_core_test(nk_app_feedback_generate_check unit/app_feedback_generate_check.c app.feedback_generate nk_app_analysis)
nk_add_core_test(nk_app_feedback_history_check unit/app_feedback_history_check.c app.feedback_history nk_app_analysis)
nk_add_core_test(nk_app_analysis_job_check unit/app_analysis_job_check.c app.analysis_job nk_app_analysis)
nk_add_core_test(nk_alarm_schedule_check unit/alarm_schedule_check.c alarm.schedule nk_alarm)
nk_add_core_test(nk_alarm_settings_check unit/alarm_settings_check.c alarm.settings nk_alarm)
nk_add_core_test(nk_ui_alarm_check unit/ui/test_ui_alarm.c ui.alarm nk_ui)
nk_add_core_test(nk_alarm_settings_data_check unit/data/test_alarm_settings.c data.alarm_settings nk_data)
nk_add_core_test(nk_ui_alarm_storage_check unit/ui/test_ui_alarm_storage.c ui.alarm_storage nk_ui)
nk_add_core_test(nk_alarm_next_check unit/alarm_next_check.c alarm.next nk_alarm)

if(TARGET SDL3::SDL3)
    nk_add_core_test(
        nk_android_analysis_check
        unit/android_analysis_check.c
        platform.android_analysis
        nk_app_analysis
        SDL3::SDL3
    )
    target_sources(nk_android_analysis_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c/android_analysis.c"
    )
    target_include_directories(nk_android_analysis_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c"
    )
endif()

if(TARGET SDL3::SDL3)
    nk_add_core_test(
        nk_android_analysis_flow_check
        unit/android_analysis_flow_check.c
        platform.android_analysis_flow
        nk_app_analysis
        SDL3::SDL3
    )
    target_sources(nk_android_analysis_flow_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c/android_analysis.c"
        "${PROJECT_SOURCE_DIR}/platform/android/c/android_analysis_flow.c"
    )
    target_include_directories(nk_android_analysis_flow_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c"
    )
endif()

nk_add_core_test(
    nk_app_result_view_check
    unit/app_result_view_check.c
    app.result_view
    nk_app_analysis
)

nk_add_core_test(
    nk_reanalysis_check
    unit/data/test_reanalysis.c
    data.reanalysis
    nk_data
)

nk_add_core_test(
    nk_app_reanalysis_check
    unit/app_reanalysis_check.c
    app.reanalysis
    nk_app_analysis
)

nk_add_core_test(
    nk_alarm_check
    unit/alarm_check.c
    alarm.snooze
    nk_alarm
)

nk_add_core_test(
    nk_alarm_state_check
    unit/alarm_state_check.c
    alarm.state
    nk_alarm
)

nk_add_core_test(
    nk_alarm_timer_check
    unit/alarm_timer_check.c
    alarm.timer
    nk_alarm
)

# Python参照実装・固定期待値・C版の分析と保存結果を比較する。
add_executable(nk_analysis_golden_check unit/analysis_golden_check.c)
target_link_libraries(nk_analysis_golden_check PRIVATE nk_options nk_app_analysis)

add_test(
    NAME analysis.golden
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/eval/check_analysis_golden.py"
            --runner $<TARGET_FILE:nk_analysis_golden_check>
            --golden-dir "${CMAKE_CURRENT_SOURCE_DIR}/golden/analysis"
            --report "${CMAKE_CURRENT_BINARY_DIR}/analysis-golden-results.json"
)

add_test(
    NAME analysis.golden_comparator
    COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/eval/check_analysis_golden.py"
            --self-test
)

set_tests_properties(analysis.golden PROPERTIES TIMEOUT 180)


# NT-03：停止依頼・停止確認中・失敗後の再操作と時計表示を確認する。
if(NK_BUILD_PC_UI)
    add_executable(
        nk_ui_alarm_ringing_check
        unit/ui/test_ui_alarm_ringing.c
    )
    target_link_libraries(nk_ui_alarm_ringing_check PRIVATE
        nk_ui
        nk_alarm
        nk_unity
        nk_options
    )
    add_test(
        NAME ui.alarm_ringing
        COMMAND nk_ui_alarm_ringing_check
    )
endif()

# アラーム通知の順序・満杯時の扱い・複数スレッドからの登録を確認する。
if(TARGET SDL3::SDL3)
    nk_add_core_test(
        nk_alarm_events_check
        unit/alarm_events_check.c
        alarm.events
        nk_alarm
        SDL3::SDL3
    )
    set_tests_properties(alarm.events PROPERTIES TIMEOUT 15)
endif()

# Androidの通知番号を、Cのアラーム通知へ正しく変換できるか確認する。
nk_add_core_test(
    nk_android_alarm_events_check
    unit/android_alarm_events_check.c
    platform.android_alarm_events
    nk_alarm
)

target_sources(nk_android_alarm_events_check PRIVATE
    "${PROJECT_SOURCE_DIR}/platform/android/c/android_alarm_events.c"
)

target_include_directories(nk_android_alarm_events_check PRIVATE
    "${PROJECT_SOURCE_DIR}/platform/android/c"
)
# 停止・スヌーズ・10分停止と、操作失敗時の状態保持を確認する。
nk_add_core_test(
    nk_alarm_control_check
    unit/alarm_control_check.c
    alarm.control
    nk_alarm
)

nk_add_core_test(
    nk_alarm_calendar_check
    unit/alarm_calendar_check.c
    alarm.calendar
    nk_alarm
)

nk_add_core_test(
    nk_alarm_checkpoint_check
    unit/alarm_checkpoint_check.c
    alarm.checkpoint
    nk_alarm
)

nk_add_core_test(
    nk_android_alarm_runtime_check
    unit/android_alarm_runtime_check.c
    platform.android_alarm_runtime
    nk_alarm
    SDL3::SDL3
)

target_sources(nk_android_alarm_runtime_check PRIVATE
    "${PROJECT_SOURCE_DIR}/platform/android/c/android_alarm_runtime.c"
    "${PROJECT_SOURCE_DIR}/platform/android/c/android_alarm_events.c"
)

target_include_directories(nk_android_alarm_runtime_check PRIVATE
    "${PROJECT_SOURCE_DIR}/platform/android/c"
    "${PROJECT_SOURCE_DIR}/src/common"
    "${PROJECT_SOURCE_DIR}/src/automode"
)

target_compile_definitions(nk_android_alarm_runtime_check PRIVATE
    NK_ANDROID_ALARM_RUNTIME_TEST=1
)

# 保存値の変換と、不正データを拒否する処理を確認する。
nk_add_core_test(
    nk_alarm_checkpoint_codec_check
    unit/alarm_checkpoint_codec_check.c
    alarm.checkpoint_codec
    nk_alarm
)

# 生成ノイズの連続性・出力範囲・種類ごとの性質を確認する。
nk_add_core_test(
    nk_sound_noise_check
    unit/sound_noise_check.c
    sound.noise
    nk_sound
)

# 音声デバイスなしで、タイマーとフェードの境界を検証する。
nk_add_core_test(
    nk_sound_envelope_check
    unit/sound_envelope_check.c
    sound.envelope
    nk_sound
)

if(TARGET nk_sound_player)
    # 自動テストではダミーデバイスを使う。
    nk_add_core_test(
        nk_sound_player_check
        unit/sound_player_check.c
        sound.player
        nk_sound_player
    )

    # 実際に音を聞くための手動確認用。CTestからは実行しない。
    add_executable(nk_sound_preview manual/sound_preview.c)
    target_link_libraries(nk_sound_preview PRIVATE nk_sound_player nk_options)
endif()

# サウンド欄の操作と、再生状態・終了処理を確認する。
if(TARGET nk_ui AND TARGET nk_sound_player)
    nk_add_core_test(
        nk_ui_sound_check
        unit/ui/test_ui_sound.c
        ui.sound
        nk_ui
        SDL3::SDL3
    )
endif()

# JNIを置き換え、計測と再生によるサービス共有を確認する。
if(TARGET SDL3::SDL3)
    nk_add_core_test(
        nk_android_night_service_check
        unit/android_night_service_check.c
        platform.android_night_service
        nk_alarm
        nk_events
        SDL3::SDL3
    )

    target_sources(nk_android_night_service_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c/android_night_service.c"
    )

    target_include_directories(nk_android_night_service_check PRIVATE
        "${PROJECT_SOURCE_DIR}/platform/android/c"
    )

    target_compile_definitions(nk_android_night_service_check PRIVATE
        NK_ANDROID_NIGHT_SERVICE_TESTING
    )
endif()

# 実際の同梱音源で、Oggの復号・終端の折り返し・再生切り替えを確認する。
if(TARGET nk_sound_player)
    nk_add_core_test(
        nk_sound_ogg_check
        unit/sound_ogg_check.c
        sound.ogg
        nk_sound_player
    )

    set_tests_properties(sound.ogg PROPERTIES
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        TIMEOUT 15
    )
endif()

# 同梱音源を相対パスから読めるよう、UIテストの作業場所をそろえる。
if(TARGET nk_ui AND TARGET nk_sound_player)
    set_tests_properties(ui.sound PROPERTIES
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    )
endif()
