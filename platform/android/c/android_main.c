#define _POSIX_C_SOURCE 200809L

#include "android_accel.h"
#include "android_alarm_runtime.h"
#include "android_bridge.h"
#include "android_consent.h"
#include "android_lvgl.h"
#include "android_night.h"
#include "android_night_service.h"
#include "android_saved_report.h"
#include "automode.h"
#include "curtain.h"
#include "data.h"
#include "data_consent.h"
#include "data_recovery.h"
#include "nk_db.h"
#include "nk_ui_store.h"
#include "ui.h"
#include "ui_alarm.h"
#include "ui_alarm_ringing.h"
#include "ui_sound.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <android/log.h>
#include <jni.h>
#include <stdio.h>
#include <time.h>

#define NK_LOG_TAG "NkAndroid"

static nk_data_recovery_report startup_recovery;
static const SDL_FRect application_return_button = {20.0f, 8.0f, 320.0f, 24.0f};

// 鳴動画面には、JNI側の状態からコピーした値だけを渡す。
static nk_alarm displayed_alarm;
static int displayed_alarm_id;
static bool alarm_screen_open;
static bool alarm_request_failed;

static bool snooze_request_failed;
static bool displayed_can_snooze;
static bool displayed_snooze_failed;
static int64_t displayed_next_utc_ms;

// 案内の文字列は、画面へ渡した後も有効な領域に保持する。
static char snooze_wait_text[160];

// 停止操作をCへ渡す。画面の切り替えはメインループに任せる。
static void alarm_stop_clicked(lv_event_t *event) {
    (void)event;

    alarm_request_failed = false;
    snooze_request_failed = false;

    nk_ui_alarm_ringing_set_active_snooze_status(false, false);
    nk_ui_alarm_ringing_set_active_stop_status(true, false);

    nk_result result = nk_android_alarm_runtime_stop(displayed_alarm_id);

    if (result != NK_OK) {
        alarm_request_failed = true;
        nk_ui_alarm_ringing_set_active_stop_status(false, true);
    }
}

// スヌーズ操作をCへ渡す。回数の変更と再予約は実行制御へ任せる。
static void alarm_snooze_clicked(lv_event_t *event) {
    (void)event;

    alarm_request_failed = false;
    snooze_request_failed = false;

    nk_ui_alarm_ringing_set_active_stop_status(false, false);
    nk_ui_alarm_ringing_set_active_snooze_status(true, false);

    nk_result result = nk_android_alarm_runtime_snooze(displayed_alarm_id);

    if (result != NK_OK) {
        snooze_request_failed = true;
        nk_ui_alarm_ringing_set_active_snooze_status(false, true);
    }
}

// 予約したUTC時刻を端末の時刻へ変換し、待機中の案内を作る。
static void show_snooze_wait_notice(const nk_android_alarm_snapshot *snapshot) {
    time_t instant = (time_t)(snapshot->next_utc_ms / 1000);
    struct tm local;
    char clock_text[16];

    if (snapshot->snooze_failed)
        (void)snprintf(
            snooze_wait_text, sizeof(snooze_wait_text),
            "スヌーズ予約を確認できません。通知から停止するか、アプリで状態を確認してください。");

    else if (snapshot->next_utc_ms > 0 && (int64_t)instant == snapshot->next_utc_ms / 1000 &&
             localtime_r(&instant, &local) != NULL &&
             strftime(clock_text, sizeof(clock_text), "%H:%M", &local) != 0)
        (void)snprintf(snooze_wait_text, sizeof(snooze_wait_text), "%sにもう一度鳴ります。",
                       clock_text);

    else
        (void)snprintf(snooze_wait_text, sizeof(snooze_wait_text),
                       "スヌーズ待ちです。予約した時刻にもう一度鳴ります。");

    nk_ui_alarm_set_schedule_status(snooze_wait_text);
}

// C側の状態を共有UIへ反映する。この関数はメインスレッドだけで呼ぶ。
static nk_result sync_alarm_screen(nk_android_lvgl *application_ui, bool *show_application) {
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);

    // 鳴動・待機・取り消しの再試行が終わるまで、通常予約の更新を止める。
    nk_android_lvgl_pause_alarm_schedule(application_ui, snapshot.busy);

    if (snapshot.alarm.state == NK_ALARM_RINGING) {
        bool open_screen = !alarm_screen_open || displayed_alarm_id != snapshot.alarm_id ||
                           displayed_can_snooze != snapshot.can_snooze ||
                           nk_ui_current() != NK_UI_ALARM_RINGING;

        displayed_alarm = snapshot.alarm;
        displayed_alarm_id = snapshot.alarm_id;

        if (open_screen) {
            alarm_request_failed = false;
            snooze_request_failed = false;

            if (!nk_ui_alarm_ringing_open_with_snooze(
                    &displayed_alarm, snapshot.snooze_min, alarm_stop_clicked,
                    snapshot.can_snooze ? alarm_snooze_clicked : NULL, NULL))
                return NK_ERROR_IO;

            displayed_can_snooze = snapshot.can_snooze;
            alarm_screen_open = true;
        }

        nk_ui_alarm_ringing_set_active_stop_status(false,
                                                   snapshot.stop_failed || alarm_request_failed);

        nk_ui_alarm_ringing_set_active_snooze_status(false, snapshot.snooze_failed ||
                                                                snooze_request_failed);

        if (!*show_application) {
            nk_result result = nk_android_lvgl_activate(application_ui);

            if (result != NK_OK)
                return result;

            *show_application = true;
        }

        return NK_OK;
    }

    bool close_screen = alarm_screen_open;

    // 同じ案内を毎フレーム設定し直さず、状態が変わったときだけ更新する。
    bool update_wait_notice =
        snapshot.alarm.state == NK_ALARM_SNOOZED &&
        (displayed_alarm.state != NK_ALARM_SNOOZED || displayed_alarm_id != snapshot.alarm_id ||
         displayed_next_utc_ms != snapshot.next_utc_ms ||
         displayed_snooze_failed != snapshot.snooze_failed || close_screen);

    displayed_alarm = snapshot.alarm;
    displayed_alarm_id = snapshot.alarm_id;
    displayed_next_utc_ms = snapshot.next_utc_ms;
    displayed_snooze_failed = snapshot.snooze_failed;

    if (close_screen) {
        nk_ui_alarm_ringing_reset();

        alarm_screen_open = false;
        alarm_request_failed = false;
        snooze_request_failed = false;

        // スヌーズ後は睡眠モードで案内を表示し、停止後はホームへ戻る。
        nk_ui_open(snapshot.alarm.state == NK_ALARM_SNOOZED ? NK_UI_NIGHT : NK_UI_HOME);
    }

    if (update_wait_notice)
        show_snooze_wait_notice(&snapshot);

    if (close_screen) {
        nk_result result = nk_android_lvgl_activate(application_ui);

        if (result != NK_OK)
            return result;

        *show_application = true;
    }

    return NK_OK;
}

/* 確認画面の戻るボタンが押されたか、同じ論理座標へ変換して調べる。 */
static bool application_return_clicked(SDL_Renderer *renderer, const SDL_Event *input) {
    if (input->type != SDL_EVENT_MOUSE_BUTTON_UP || input->button.button != SDL_BUTTON_LEFT)
        return false;
    SDL_Event event = *input;
    if (!SDL_ConvertEventToRenderCoordinates(renderer, &event))
        return false;
    return event.button.x >= application_return_button.x &&
           event.button.x < application_return_button.x + application_return_button.w &&
           event.button.y >= application_return_button.y &&
           event.button.y < application_return_button.y + application_return_button.h;
}

/* 計測・結果の確認画面に、通常の共有UIへ戻るボタンを描く。 */
static bool draw_application_return(SDL_Renderer *renderer) {
    return SDL_SetRenderDrawColor(renderer, 45, 80, 120, 255) &&
           SDL_RenderFillRect(renderer, &application_return_button) &&
           SDL_SetRenderDrawColor(renderer, 235, 240, 245, 255) &&
           SDL_RenderDebugText(renderer, 32.0f, 16.0f, "Back to app");
}

static int show_saved_report(void) {
    unsigned char key[NK_ANDROID_DB_KEY_SIZE] = {0};
    char *directory = SDL_GetPrefPath("Mikan-32", "Nemunoki");
    char *path = NULL;
    nk_android_saved_report report = {0};
    char text[1024];
    nk_result result = NK_ERROR_IO;
    if (directory != NULL && SDL_asprintf(&path, "%snemunoki.db", directory) >= 0) {
        result = nk_android_bridge_db_key(key, sizeof(key));
        if (result == NK_OK) {
            result = nk_android_saved_report_read(path, key, sizeof(key), &report);
        }
    }
    nk_android_bridge_clear_key(key, sizeof(key));
    SDL_free(path);
    SDL_free(directory);
    if (result == NK_OK) {
        result = nk_android_saved_report_format(&report, text, sizeof(text));
    }
    if (result != NK_OK) {
        (void)snprintf(text, sizeof(text), "TM02 stored report failed: result=%d", (int)result);
    }
    (void)__android_log_print(result == NK_OK ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR, NK_LOG_TAG,
                              "%s", text);
    if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "TM-02 saved measurement", text,
                                  NULL)) {
        SDL_Log("Saved report dialog failed: %s", SDL_GetError());
    }
    return result == NK_OK ? 0 : 1;
}

JNIEXPORT void JNICALL Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnLaunch(
    JNIEnv *env, jclass bridge_class, jint reason, jint id);

static bool read_cipher_version(char *buffer, size_t buffer_size) {
    sqlite3 *database = NULL;
    sqlite3_stmt *statement = NULL;
    bool success = false;

    if (sqlite3_open(":memory:", &database) == SQLITE_OK &&
        sqlite3_prepare_v2(database, "PRAGMA cipher_version;", -1, &statement, NULL) == SQLITE_OK &&
        sqlite3_step(statement) == SQLITE_ROW) {
        const unsigned char *version = sqlite3_column_text(statement, 0);
        if (version != NULL && version[0] != '\0') {
            int length = snprintf(buffer, buffer_size, "SQLCipher: %s", (const char *)version);
            success = length >= 0 && (size_t)length < buffer_size;
        }
    }
    if (sqlite3_finalize(statement) != SQLITE_OK) {
        success = false;
    }
    if (database != NULL && sqlite3_close(database) != SQLITE_OK) {
        success = false;
    }
    return success;
}

static nk_result open_application_database(nk_data **out_data, int *out_has_consent) {
    unsigned char key[NK_ANDROID_DB_KEY_SIZE] = {0};
    char *directory = NULL;
    char *path = NULL;
    nk_result result;

    if (out_data == NULL || out_has_consent == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    *out_data = NULL;
    *out_has_consent = 0;
    startup_recovery = (nk_data_recovery_report){0};

    directory = SDL_GetPrefPath("Mikan-32", "Nemunoki");
    if (directory == NULL) {
        result = NK_ERROR_IO;
        goto cleanup;
    }
    if (SDL_asprintf(&path, "%snemunoki.db", directory) < 0) {
        result = NK_ERROR_MEMORY;
        goto cleanup;
    }

    result = nk_android_bridge_db_key(key, sizeof(key));
    if (result != NK_OK) {
        goto cleanup;
    }
    result = nk_data_open(out_data, path, key, sizeof(key));
    nk_android_bridge_clear_key(key, sizeof(key));
    if (result != NK_OK) {
        goto cleanup;
    }
    result = nk_data_create_schema(*out_data);
    if (result != NK_OK) {
        goto cleanup;
    }

    if (!nk_android_accel_is_active()) {
        SDL_Time now;
        if (!SDL_GetCurrentTime(&now) || now < 0) {
            result = NK_ERROR_IO;
            goto cleanup;
        }
        result = nk_data_recover_unfinished(*out_data, (int64_t)(now / 1000000), &startup_recovery);
        if (result != NK_OK) {
            goto cleanup;
        }
        (void)__android_log_print(
            ANDROID_LOG_INFO, NK_LOG_TAG,
            "Recovery check: recovered=%d interrupted=%d user_stops=%d epochs_added=%d q04=%d",
            startup_recovery.recovered_sessions, startup_recovery.interrupted_sessions,
            startup_recovery.completed_user_stops, startup_recovery.added_epochs,
            startup_recovery.q04_sessions);
        if (startup_recovery.has_interruption) {
            (void)__android_log_print(
                ANDROID_LOG_INFO, NK_LOG_TAG,
                "Q04 stored: session=%lld end_reason=SERVICE_KILLED gap_start_ms=%lld "
                "gap_end_ms=%lld duration_ms=%lld",
                (long long)startup_recovery.interrupted_session_id,
                (long long)startup_recovery.gap_start_ms, (long long)startup_recovery.gap_end_ms,
                (long long)(startup_recovery.gap_end_ms - startup_recovery.gap_start_ms));
        }
    }
    result = nk_db_bind(*out_data);
    if (result == NK_OK) {
        result = nk_data_has_versioned_consent(*out_data, NK_DATA_CONSENT_CURRENT_VERSION_TEXT,
                                               out_has_consent);
    }

cleanup:
    nk_android_bridge_clear_key(key, sizeof(key));
    SDL_free(path);
    SDL_free(directory);
    if (result != NK_OK) {
        *out_has_consent = 0;
    }
    return result;
}

static void recovery_time_text(char *buffer, size_t size, const char *label, int64_t utc_ms) {
    time_t instant = (time_t)(utc_ms / 1000);
    struct tm local;
    char time_text[32];
    if ((int64_t)instant == utc_ms / 1000 && localtime_r(&instant, &local) != NULL &&
        strftime(time_text, sizeof(time_text), "%m-%d %H:%M:%S", &local) != 0) {
        (void)snprintf(buffer, size, "%s%s", label, time_text);
    } else {
        (void)snprintf(buffer, size, "%sUTC ms %lld", label, (long long)utc_ms);
    }
}

static bool draw_recovery_status(SDL_Renderer *renderer) {
    char id[64];
    char from[64];
    char to[64];
    if (!startup_recovery.has_interruption) {
        return startup_recovery.recovered_sessions == 0 ||
               SDL_RenderDebugText(renderer, 20.0f, 470.0f, "Previous recording finalized");
    }
    (void)snprintf(id, sizeof(id), "Previous Q04 session: %lld",
                   (long long)startup_recovery.interrupted_session_id);
    recovery_time_text(from, sizeof(from), "From: ", startup_recovery.gap_start_ms);
    recovery_time_text(to, sizeof(to), "To:   ", startup_recovery.gap_end_ms);
    return SDL_RenderDebugText(renderer, 20.0f, 470.0f, id) &&
           SDL_RenderDebugText(renderer, 20.0f, 495.0f, "Recording was interrupted") &&
           SDL_RenderDebugText(renderer, 20.0f, 520.0f, from) &&
           SDL_RenderDebugText(renderer, 20.0f, 545.0f, to) &&
           SDL_RenderDebugText(renderer, 20.0f, 575.0f, "Start: last valid saved epoch");
}

// 再生前に通知の許可を確認し、夜間サービスを確保する。
static bool sound_service_start(void *userdata) {
    (void)userdata;

    int allowed = 0;
    nk_result result = nk_android_bridge_notifications_allowed(&allowed);

    if (result != NK_OK || !allowed) {
        SDL_SetError("Notification permission is required for background sound");
        return false;
    }

    result = nk_android_bridge_playback_start();

    if (result != NK_OK) {
        SDL_SetError("Cannot start playback service: %d", (int)result);
        return false;
    }

    return true;
}

// 再生終了後に再生側の利用だけを外す。
// 更新に失敗した場合は、メインループで再試行する。
static void sound_service_stop(void *userdata) {
    (void)userdata;

    nk_result result = nk_android_bridge_playback_stop();

    if (result != NK_OK)
        SDL_Log("Playback service release will retry: %d", (int)result);
}

int main(int argc, char *argv[]) {
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    nk_android_lvgl *application_ui = NULL;
    bool show_application = false;
    nk_data *database = NULL;
    char cipher_version[96];
    const char *database_status;
    const char *consent_status;
    nk_result database_result;
    bool running = true;
    int has_consent = 0;
    int exit_code = 0;

    (void)argc;
    (void)argv;

    if (!read_cipher_version(cipher_version, sizeof(cipher_version))) {
        (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "SQLCipher version check failed");
        return 1;
    }
    (void)__android_log_print(ANDROID_LOG_INFO, NK_LOG_TAG, "%s", cipher_version);

    nk_android_night_ui_init();
    /* 戻るキーはC側で処理し、設定画面を閉じたり共有UIへ戻したりする。 */
    (void)SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");
    // 背景移行中もSDLの処理と音声を続け、描画だけを止める。
    (void)SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    if (argc == 2 && strcmp(argv[1], "--tm02-report-only") == 0) {
        int report_result = show_saved_report();
        SDL_Quit();
        return report_result;
    }

    database_result = open_application_database(&database, &has_consent);
    if (database_result == NK_OK) {
        database_status = "Encrypted DB: ready";
        consent_status =
            has_consent ? "Measurement consent: granted" : "Measurement consent: not granted";
        (void)__android_log_print(ANDROID_LOG_INFO, NK_LOG_TAG,
                                  "Encrypted DB ready; measurement consent=%d", has_consent);
    } else {
        database_status = "Encrypted DB: error";
        consent_status = "Measurement consent: unavailable";
        exit_code = 1;
        (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG,
                                  "Database initialization failed: %d", (int)database_result);
        if (database != NULL) {
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "Database detail: %s",
                                      nk_data_last_error(database));
        }
    }

    if (!SDL_CreateWindowAndRenderer("Nemunoki", 720, 1280, SDL_WINDOW_RESIZABLE, &window,
                                     &renderer)) {
        SDL_Log("Window creation failed: %s", SDL_GetError());
        exit_code = 1;
        goto cleanup;
    }
    if (!SDL_SetRenderLogicalPresentation(renderer, 360, 640, SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
        SDL_Log("Display setup failed: %s", SDL_GetError());
        exit_code = 1;
        goto cleanup;
    }

    if (database_result == NK_OK) {
        nk_android_bridge_init_automode();
        nk_result analysis_init = nk_android_night_ui_analysis_init();
        if (analysis_init != NK_OK) {
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG,
                                      "Analysis initialization failed: %d", (int)analysis_init);
            exit_code = 1;
        }
    }

    if (database_result == NK_OK && !has_consent) {
        nk_result consent_result = nk_android_consent_request(window, database, &has_consent);
        if (consent_result == NK_OK) {
            consent_status =
                has_consent ? "Measurement consent: granted" : "Measurement consent: not granted";
        } else {
            consent_status = "Measurement consent: unavailable";
            exit_code = 1;
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG,
                                      "Consent confirmation failed: %d", (int)consent_result);
        }
    }

    if (database_result == NK_OK) {
        nk_result ui_result = nk_android_lvgl_create(
            renderer, database, "fonts/NotoSansJP-Regular.ttf", &application_ui);
        if (ui_result == NK_OK) {
            // 再生操作を、既存の夜間サービスへ接続する。
            const nk_ui_sound_platform_ops sound_ops = {sound_service_start, sound_service_stop,
                                                        NULL};

            if (!nk_ui_sound_set_platform(&sound_ops)) {
                SDL_Log("Sound service connection failed");
                exit_code = 1;
                goto cleanup;
            }

            show_application = true;
        } else {
            SDL_Log("Shared UI initialization failed: %d (%s)", (int)ui_result, SDL_GetError());
            exit_code = 1;
        }
    }

    bool drawing_enabled = true;
    while (running) {
        // UIの設定はメインスレッドで読み、Cの実行制御へコピーする。
        if (application_ui != NULL) {
            nk_alarm_settings settings = nk_ui_alarm_get_settings();
            nk_android_alarm_runtime_configure(&settings);
        }

        // 描画の有無にかかわらず、受信済み通知と期限を確認する。
        nk_result alarm_update = nk_android_alarm_runtime_process();

        if (alarm_update != NK_OK)
            SDL_Log("Alarm update failed: %d", (int)alarm_update);
        nk_result analysis_update = nk_android_night_ui_update();
        if (analysis_update != NK_OK) {
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "Analysis update failed: %d",
                                      (int)analysis_update);
        }
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            }
            if (event.type == SDL_EVENT_KEY_DOWN &&
                (event.key.key == SDLK_ESCAPE || event.key.key == SDLK_AC_BACK)) {
                if (application_ui != NULL && !show_application) {
                    nk_ui_store_init();
                    nk_ui_open(nk_ui_current());
                    if (nk_android_lvgl_activate(application_ui) == NK_OK)
                        show_application = true;
                    else {
                        exit_code = 1;
                        running = false;
                    }
                } else if (show_application) {
                    // 鳴動中は、戻るキーだけで画面を閉じない。
                    if (nk_ui_alarm_ringing_is_active())
                        continue;
                    /* 計測中は、戻るキーだけで計測を終了させない。 */
                    if (!nk_ui_back() && !nk_android_accel_is_active())
                        running = false;
                } else
                    running = false;
                if (!running)
                    break;
                continue;
            }
            if (!running) {
                break;
            }
            if (event.type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
                drawing_enabled = false;
                nk_android_lvgl_reset_input(application_ui);
            } else if (event.type == SDL_EVENT_DID_ENTER_FOREGROUND) {
                drawing_enabled = true;
                if (show_application && nk_android_lvgl_activate(application_ui) != NK_OK) {
                    exit_code = 1;
                    running = false;
                    break;
                }
            }
            if (drawing_enabled) {
                if (show_application) {
                    nk_result input_result = nk_android_lvgl_event(application_ui, &event);
                    if (input_result != NK_OK)
                        SDL_Log("Shared UI input failed: %d", (int)input_result);
                    continue;
                }
                if (application_ui != NULL && application_return_clicked(renderer, &event)) {
                    nk_ui_store_init();
                    nk_ui_open(nk_ui_current());
                    if (nk_android_lvgl_activate(application_ui) == NK_OK)
                        show_application = true;
                    else {
                        exit_code = 1;
                        running = false;
                    }
                    continue;
                }
                /* 操作失敗でもアプリ全体を終了せず、再操作できるよう戻り値は使わない。 */
                (void)nk_android_night_ui_event(database_result == NK_OK ? database : NULL,
                                                renderer, &event);
                if (nk_android_night_ui_take_records_deleted()) {
                    startup_recovery = (nk_data_recovery_report){0};
                }
                if (database_result == NK_OK) {
                    int agreed = 0;
                    nk_result consent_read = nk_data_has_versioned_consent(
                        database, NK_DATA_CONSENT_CURRENT_VERSION_TEXT, &agreed);
                    consent_status = consent_read == NK_OK && agreed
                                         ? "Measurement consent: granted"
                                         : "Measurement consent: not granted";
                }
            }
        }
        if (!running) {
            break;
        }
        // JNI通知からの停止を、SDLメインスレッドで実行する。
        if (nk_android_bridge_take_playback_stop())
            nk_ui_sound_stop(false);

        // 背景や確認画面でも、期限と音声デバイスの状態は確認する。
        nk_ui_sound_update(drawing_enabled && show_application);

        // 計測側へ渡すのは、選択中の音源ではなく実際の出力状態。
        nk_android_bridge_set_sound_audible(nk_ui_sound_is_audible());

        nk_result service_update = nk_android_bridge_night_update(SDL_GetTicks());

        if (service_update != NK_OK)
            SDL_Log("Night service update failed: %d", (int)service_update);
        // 描画できるときにだけ、LVGLの画面や部品を操作する。
        if (drawing_enabled && application_ui != NULL) {
            nk_result alarm_ui_result = sync_alarm_screen(application_ui, &show_application);

            if (alarm_ui_result != NK_OK)
                SDL_Log("Alarm UI update failed: %d", (int)alarm_ui_result);
        }
        if (!drawing_enabled) {
            SDL_Delay(100);
            continue;
        }
        if (show_application) {
            if (nk_android_lvgl_draw(application_ui) != NK_OK) {
                SDL_Log("Shared UI rendering failed: %s", SDL_GetError());
                exit_code = 1;
                break;
            }
            if (nk_android_lvgl_take_check_request(application_ui) &&
                !nk_ui_alarm_ringing_is_active()) {
                nk_android_lvgl_reset_input(application_ui);
                if (!SDL_SetRenderLogicalPresentation(renderer, 360, 640,
                                                      SDL_LOGICAL_PRESENTATION_LETTERBOX)) {
                    exit_code = 1;
                    break;
                }
                show_application = false;
            }
            SDL_Delay(16);
            continue;
        }
        if (!SDL_SetRenderDrawColor(renderer, 20, 25, 35, 255) || !SDL_RenderClear(renderer) ||
            !SDL_SetRenderDrawColor(renderer, 235, 240, 245, 255) ||
            !SDL_RenderDebugText(renderer, 20.0f, 40.0f, "Nemunoki - Android startup check") ||
            (application_ui != NULL && !draw_application_return(renderer)) ||
            (application_ui == NULL && database_result == NK_OK &&
             !SDL_RenderDebugText(renderer, 20.0f, 16.0f, "Shared UI: initialization failed")) ||
            !SDL_RenderDebugText(renderer, 20.0f, 80.0f, cipher_version) ||
            !SDL_RenderDebugText(renderer, 20.0f, 120.0f, database_status) ||
            !SDL_RenderDebugText(renderer, 20.0f, 160.0f, consent_status) ||
            !SDL_RenderDebugText(renderer, 20.0f, 200.0f, "Accelerometer mode; encrypted DB") ||
            nk_android_night_ui_draw(renderer) != NK_OK || !draw_recovery_status(renderer) ||
            !SDL_RenderPresent(renderer)) {
            SDL_Log("Rendering failed: %s", SDL_GetError());
            exit_code = 1;
            break;
        }
        SDL_Delay(100);
    }

cleanup:
    // 計測や画面を解放する前に、再生側の利用を終了する。
    nk_ui_sound_shutdown();
    nk_android_bridge_set_sound_audible(false);

    // この下は既存の終了処理を残す。
    if (nk_android_night_ui_shutdown() != NK_OK) {
        (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "Night service shutdown failed");
        exit_code = 1;
    }
    nk_android_lvgl_destroy(application_ui);
    // UIだけの状態を解除する。受信箱やアラーム制御は初期化し直さない。
    alarm_screen_open = false;
    alarm_request_failed = false;
    snooze_request_failed = false;
    displayed_alarm = (nk_alarm){0};
    displayed_alarm_id = 0;
    displayed_can_snooze = false;
    displayed_snooze_failed = false;
    displayed_next_utc_ms = 0;
    snooze_wait_text[0] = '\0';
    if (renderer != NULL) {
        SDL_DestroyRenderer(renderer);
    }
    if (window != NULL) {
        SDL_DestroyWindow(window);
    }
    nk_automode_deinit();
    nk_curtain_deinit();
    nk_db_close(); /* Unbind the borrowed UI connection before closing it. */
    if (database != NULL) {
        nk_result close_result = nk_data_close(database);
        if (close_result != NK_OK) {
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_LOG_TAG, "Database close failed: %d",
                                      (int)close_result);
            exit_code = 1;
        }
    }
    SDL_Quit();
    return exit_code;
}

// Androidから起動理由を受け取り、アラーム状態の復帰をCの実行制御へ渡す。
JNIEXPORT void JNICALL Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnLaunch(
    JNIEnv *env, jclass bridge_class, jint reason, jint id) {
    (void)env;
    (void)bridge_class;

    (void)__android_log_print(ANDROID_LOG_INFO, NK_LOG_TAG, "Application launched: reason=%d id=%d",
                              (int)reason, (int)id);

    nk_result result = nk_android_alarm_runtime_on_launch((int)reason, (int)id);

    // 保存値なしは予約到来待ちとして扱い、それ以外の失敗だけを記録する。
    if (result != NK_OK && result != NK_ERROR_NOT_RUNNING)
        (void)__android_log_print(ANDROID_LOG_WARN, NK_LOG_TAG,
                                  "Alarm launch recovery failed: id=%d result=%d", (int)id,
                                  (int)result);
}
