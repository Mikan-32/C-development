#include "android_night.h"

#include "android_accel.h"
#include "android_analysis_flow.h"
#include "android_bridge.h"
#include "android_consent.h"
#include "android_recording.h"
#include "data_consent.h"

#include <SDL3/SDL_system.h>
#include <android/log.h>

static const SDL_FRect start_button = {20.0f, 300.0f, 150.0f, 50.0f};
static const SDL_FRect stop_button = {190.0f, 300.0f, 150.0f, 50.0f};
static const SDL_FRect privacy_button = {20.0f, 438.0f, 320.0f, 25.0f};
static const char *action_status = "Tap START to record accelerometer";
static bool start_requested;
static bool records_deleted;

/* 現在の実機確認画面・計測側で使っている固定目標。設定画面の値を接続する際はここへ渡す。 */
#define NK_ANDROID_ANALYSIS_TARGET_MIN 420

static nk_android_analysis_flow *analysis_flow;
static nk_app_job_status last_analysis_status;
static const SDL_FRect retry_button = {20.0f, 610.0f, 320.0f, 24.0f};

static void SDLCALL notification_permission_result(void *userdata, const char *permission,
                                                   bool granted) {
    (void)userdata;
    (void)__android_log_print(ANDROID_LOG_INFO, "NkAndroid", "Permission result: %s granted=%d",
                              permission, granted ? 1 : 0);
    /* A permission result never starts the service automatically. */
}

void nk_android_night_ui_init(void) {
    action_status = "Tap START to record accelerometer";
    start_requested = false;
    records_deleted = false;
    /* タッチ変換の補助設定なので、設定成否で計測を失敗扱いにしない。 */
    (void)SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
}

static nk_result analysis_key(void *userdata, unsigned char *key, size_t size) {
    (void)userdata;
    return nk_android_bridge_db_key(key, size);
}

nk_result nk_android_night_ui_analysis_init(void) {
    if (analysis_flow != NULL || nk_android_accel_is_active()) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    char *directory = SDL_GetPrefPath("Mikan-32", "Nemunoki");
    char *path = NULL;
    nk_result result = NK_ERROR_IO;
    if (directory != NULL) {
        result = SDL_asprintf(&path, "%snemunoki.db", directory) < 0
                     ? NK_ERROR_MEMORY
                     : nk_android_analysis_flow_create(path, NK_ANDROID_ANALYSIS_TARGET_MIN,
                                                       analysis_key, NULL, &analysis_flow);
    }
    SDL_free(path);
    SDL_free(directory);
    if (result == NK_OK) {
        last_analysis_status = (nk_app_job_status){0};
        nk_android_recording_set_saved_callback(nk_android_analysis_flow_notify_saved,
                                                analysis_flow);
    }
    return result;
}

static nk_result analysis_time(int64_t *now_ms, int *tz_min) {
    SDL_Time now;
    SDL_DateTime local;
    if (!SDL_GetCurrentTime(&now) || now < 0 || !SDL_TimeToDateTime(now, &local, true) ||
        local.utc_offset % 60 != 0 || local.utc_offset / 60 < -840 || local.utc_offset / 60 > 840) {
        return NK_ERROR_IO;
    }
    *now_ms = (int64_t)(now / 1000000);
    *tz_min = local.utc_offset / 60;
    return NK_OK;
}

nk_result nk_android_night_ui_update(void) {
    if (analysis_flow == NULL) {
        return NK_OK;
    }
    int64_t now_ms = -1;
    int tz_min = 0;
    if (analysis_time(&now_ms, &tz_min) != NK_OK) {
        /* 時刻を作れない場合は、不正時刻として開始を拒否し、再試行可能な失敗にする。 */
        now_ms = -1;
    }
    nk_result result = nk_android_analysis_flow_update(analysis_flow, now_ms, tz_min);
    nk_app_job_status status;
    nk_result read = nk_android_analysis_flow_status(analysis_flow, &status);
    if (read != NK_OK) {
        return read;
    }
    if (status.state != last_analysis_status.state ||
        status.session_id != last_analysis_status.session_id ||
        status.result != last_analysis_status.result ||
        status.attempt != last_analysis_status.attempt) {
        (void)__android_log_print(
            status.state == NK_APP_JOB_FAILED ? ANDROID_LOG_ERROR : ANDROID_LOG_INFO, "NkAndroid",
            "Analysis state: session=%lld state=%d phase=%d result=%d attempt=%llu",
            (long long)status.session_id, (int)status.state, (int)status.phase, (int)status.result,
            (unsigned long long)status.attempt);
        last_analysis_status = status;
    }
    return result;
}

static bool analysis_failed(void) {
    nk_app_job_status status;
    return analysis_flow != NULL &&
           nk_android_analysis_flow_status(analysis_flow, &status) == NK_OK &&
           status.state == NK_APP_JOB_FAILED;
}

static const char *analysis_status_text(void) {
    nk_app_job_status status;
    if (analysis_flow == NULL || nk_android_analysis_flow_status(analysis_flow, &status) != NK_OK) {
        return "Analysis: unavailable";
    }
    switch (status.state) {
    case NK_APP_JOB_RUNNING:
        return "Analysis: running";
    case NK_APP_JOB_SUCCEEDED:
        return "Analysis: saved";
    case NK_APP_JOB_FAILED:
        return "Analysis: failed; tap RETRY";
    default:
        return "Analysis: idle";
    }
}

static nk_result request_start(nk_data *data) {
    int has_consent = 0;
    int notifications_allowed = 0;
    nk_result result;

    if (data == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (analysis_flow == NULL) {
        return NK_ERROR_IO;
    }
    if (nk_android_analysis_flow_busy(analysis_flow)) {
        return NK_ERROR_ALREADY_RUNNING;
    }

    result =
        nk_data_has_versioned_consent(data, NK_DATA_CONSENT_CURRENT_VERSION_TEXT, &has_consent);
    if (result != NK_OK) {
        return result;
    }
    if (!has_consent) {
        return NK_ERROR_CONSENT_REQUIRED;
    }
    if (nk_android_bridge_night_state() == NK_ANDROID_NIGHT_STARTED) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    result = nk_android_bridge_notifications_allowed(&notifications_allowed);
    if (result != NK_OK) {
        return result;
    }
    if (!notifications_allowed) {
        if (SDL_GetAndroidSDKVersion() >= 33) {
            if (!SDL_RequestAndroidPermission("android.permission.POST_NOTIFICATIONS",
                                              notification_permission_result, NULL)) {
                return NK_ERROR_IO;
            }
        }
        return NK_ERROR_PERMISSION_REQUIRED;
    }
    result = nk_android_accel_prepare();
    if (result != NK_OK) {
        return result;
    }
    result =
        nk_android_bridge_night_start(0, "ねむのき", "加速度の計測と暗号化保存中（マイクなし）");
    if (result == NK_OK) {
        start_requested = true;
    } else {
        nk_android_accel_request_stop();
    }
    return result;
}

static bool contains(const SDL_FRect *button, float x, float y) {
    return x >= button->x && x < button->x + button->w && y >= button->y &&
           y < button->y + button->h;
}

static nk_result privacy_action(nk_data *data, SDL_Renderer *renderer) {
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "戻る"},
        {0, 1, "同意を取り消す"},
        {0, 2, "停止済みの記録をすべて削除"},
        {0, 3, "計測への同意を確認する"}};
    const SDL_MessageBoxData dialog = {
        SDL_MESSAGEBOX_INFORMATION,
        SDL_GetRenderWindow(renderer),
        "データと同意",
        "同意を取り消すと計測を停止します。\n"
        "記録を削除する場合は、先に計測の停止完了を待ってください。\n"
        "削除を選ぶと、保存された計測記録をすべて削除します。",
        4,
        buttons,
        NULL};
    int selected = 0;
    if (data == NULL || !SDL_ShowMessageBox(&dialog, &selected)) {
        return NK_ERROR_IO;
    }
    if (selected == 1) {
        if (!nk_data_consent_set_agreed(false, 0)) {
            action_status = "Consent revoke failed; check log";
            return NK_ERROR_DATABASE;
        }
        nk_result result = nk_android_bridge_night_stop();
        action_status =
            result == NK_OK ? "Consent revoked; stopping recording" : "Stop failed; check log";
        return result;
    }
    if (selected == 2) {
        if (nk_android_accel_is_active() || nk_android_analysis_flow_busy(analysis_flow)) {
            action_status = "Wait for recording and analysis";
            return NK_ERROR_ALREADY_RUNNING;
        }
        nk_result result =
            analysis_flow != NULL ? nk_android_analysis_flow_reset(analysis_flow) : NK_OK;
        if (result != NK_OK) {
            action_status = "Analysis cleanup failed; retry";
            return result;
        }
        result = nk_data_delete_all_sessions(data);
        records_deleted = result == NK_OK;
        action_status = result == NK_OK ? "Saved recordings deleted" : "Delete failed; check log";
        return result;
    }
    if (selected == 3) {
        int agreed = 0;
        nk_result result = nk_android_consent_request(SDL_GetRenderWindow(renderer), data, &agreed);
        action_status =
            result == NK_OK && agreed ? "Consent granted; tap START" : "Consent not granted";
        return result;
    }
    return NK_OK;
}

nk_result nk_android_night_ui_event(nk_data *data, SDL_Renderer *renderer, const SDL_Event *input) {
    SDL_Event event;
    nk_result result;

    if (renderer == NULL || input == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (input->type != SDL_EVENT_MOUSE_BUTTON_UP || input->button.button != SDL_BUTTON_LEFT) {
        return NK_OK;
    }
    event = *input;
    if (!SDL_ConvertEventToRenderCoordinates(renderer, &event)) {
        return NK_ERROR_IO;
    }
    if (contains(&start_button, event.button.x, event.button.y)) {
        result = request_start(data);
        switch (result) {
        case NK_OK:
            action_status = "Start requested";
            break;
        case NK_ERROR_CONSENT_REQUIRED:
            action_status = "Measurement consent is required";
            break;
        case NK_ERROR_PERMISSION_REQUIRED:
            action_status = "Allow notifications; tap START again";
            break;
        case NK_ERROR_ALREADY_RUNNING:
            action_status = "Wait for recording or analysis";
            break;
        case NK_ERROR_ARGUMENT:
            action_status = "Database is unavailable";
            break;
        default:
            action_status = "Start failed; check log";
            break;
        }
    } else if (contains(&stop_button, event.button.x, event.button.y)) {
        result = nk_android_bridge_night_stop();
        action_status = result == NK_OK ? "Stop requested" : "Stop failed; check log";
    } else if (contains(&privacy_button, event.button.x, event.button.y)) {
        result = privacy_action(data, renderer);
    } else if (analysis_failed() && contains(&retry_button, event.button.x, event.button.y)) {
        int64_t now_ms;
        int tz_min;
        result = analysis_time(&now_ms, &tz_min);
        if (result == NK_OK) {
            result = nk_android_analysis_flow_retry(analysis_flow, now_ms, tz_min);
        }
        action_status = result == NK_OK ? "Analysis retry started" : "Analysis retry failed";
    } else {
        return NK_OK;
    }
    (void)__android_log_print(ANDROID_LOG_INFO, "NkAndroid", "Night service action result: %d",
                              (int)result);
    return result;
}

static bool draw_button(SDL_Renderer *renderer, const SDL_FRect *button, const char *label) {
    return SDL_SetRenderDrawColor(renderer, 45, 80, 120, 255) &&
           SDL_RenderFillRect(renderer, button) &&
           SDL_SetRenderDrawColor(renderer, 235, 240, 245, 255) &&
           SDL_RenderDebugText(renderer, button->x + 12.0f, button->y + 20.0f, label);
}

nk_result nk_android_night_ui_draw(SDL_Renderer *renderer) {
    const char *state_text;
    if (renderer == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    switch (nk_android_bridge_night_state()) {
    case NK_ANDROID_NIGHT_STARTED:
        state_text = "Night service: running";
        break;
    case NK_ANDROID_NIGHT_STOPPED:
        state_text = "Night service: stopped";
        break;
    default:
        state_text = "Night service: failed";
        break;
    }
    if (!SDL_SetRenderDrawColor(renderer, 235, 240, 245, 255) ||
        !SDL_RenderDebugText(renderer, 20.0f, 240.0f, state_text) ||
        !draw_button(renderer, &start_button, "START service") ||
        !draw_button(renderer, &stop_button, "STOP service") ||
        !draw_button(renderer, &privacy_button, "PRIVACY") ||
        !SDL_RenderDebugText(renderer, 20.0f, 380.0f, action_status) ||
        !SDL_RenderDebugText(renderer, 20.0f, 420.0f, nk_android_accel_status()) ||
        !SDL_RenderDebugText(renderer, 20.0f, 590.0f, analysis_status_text()) ||
        (analysis_failed() && !draw_button(renderer, &retry_button, "RETRY analysis"))) {
        return NK_ERROR_IO;
    }
    return NK_OK;
}

bool nk_android_night_ui_take_records_deleted(void) {
    bool deleted = records_deleted;
    records_deleted = false;
    return deleted;
}

nk_result nk_android_night_ui_shutdown(void) {
    nk_result accel_result = nk_android_accel_shutdown();
    nk_result service_result = NK_OK;
    nk_result analysis_result = NK_OK;
    if (!nk_android_accel_is_active()) {
        nk_android_recording_set_saved_callback(NULL, NULL);
        analysis_result = nk_android_night_ui_update();
        nk_result destroyed = nk_android_analysis_flow_destroy(&analysis_flow);
        if (destroyed != NK_OK) {
            analysis_result = destroyed;
        }
    } else {
        /* 通知元が動いている間は、そのuserdataを解放しない。 */
        analysis_result = NK_ERROR_IO;
    }
    if (start_requested || nk_android_bridge_night_state() == NK_ANDROID_NIGHT_STARTED) {
        service_result = nk_android_bridge_night_stop();
    }
    return accel_result != NK_OK      ? accel_result
           : analysis_result != NK_OK ? analysis_result
                                      : service_result;
}

/* END NK_ANDROID_NIGHT_C */
