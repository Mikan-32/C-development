#include "android_night.h"

#include "android_accel.h"
#include "android_analysis_flow.h"
#include "android_bridge.h"
#include "android_consent.h"
#include "android_recording.h"
#include "automode.h"
#include "data_consent.h"
#include "data_feedback.h"
#include "result_view.h"

#include <SDL3/SDL_system.h>
#include <android/log.h>
#include <stdio.h>
#include <string.h>

/*
 * 診断ログの出力失敗は、計測・保存など本来の処理結果を変えない。
 * このため、このファイルの__android_log_printの戻り値は使わない。
 */

/* 現在の実機確認画面・計測側で使っている固定目標。設定画面の値を接続する際はここへ渡す。 */
#define NK_ANDROID_ANALYSIS_TARGET_MIN 420

static nk_android_analysis_flow *analysis_flow;
static nk_app_job_status last_analysis_status;
static const SDL_FRect retry_button = {20.0f, 610.0f, 320.0f, 24.0f};

static const SDL_FRect start_button = {20.0f, 300.0f, 150.0f, 50.0f};
static const SDL_FRect stop_button = {190.0f, 300.0f, 150.0f, 50.0f};
static const SDL_FRect privacy_button = {20.0f, 438.0f, 320.0f, 25.0f};
static const char *action_status = "Tap START to record accelerometer";
static bool start_requested;
static bool records_deleted;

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
    /* タッチ変換の補助ヒント。設定成否によって計測の開始・停止を失敗扱いにしない。 */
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
        /* DB復旧後に呼ばれる。読み取り・分析・保存は次のupdateから別スレッドで行う。 */
        result = nk_android_analysis_flow_reanalyze(analysis_flow);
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
    if (status.reanalysis) {
        static char text[80];
        if (status.state == NK_APP_JOB_RUNNING) {
            if (status.total == 0) {
                return "Reanalysis: checking records";
            }
            (void)SDL_snprintf(text, sizeof(text), "Reanalysis: running %zu/%zu", status.completed,
                               status.total);
            return text;
        }
        if (status.state == NK_APP_JOB_FAILED) {
            return "Reanalysis: failed; tap RETRY";
        }
        if (status.state == NK_APP_JOB_IDLE) {
            return "Reanalysis: queued";
        }
        return status.total == 0 ? "Analysis: up to date" : "Reanalysis: saved";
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

static bool analysis_succeeded(void) {
    nk_app_job_status status;
    return analysis_flow != NULL && !nk_android_analysis_flow_busy(analysis_flow) &&
           nk_android_analysis_flow_status(analysis_flow, &status) == NK_OK &&
           status.state == NK_APP_JOB_SUCCEEDED && status.total > 0;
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
    nk_app_job_status analysis_status;
    result = nk_android_analysis_flow_status(analysis_flow, &analysis_status);
    if (result != NK_OK) {
        return result;
    }
    if (analysis_status.reanalysis && analysis_status.state == NK_APP_JOB_FAILED) {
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
        /* ADR-0009 動作 3: 「おやすみ」で計測を始めたら、自動モード中はカーテンを閉める */
        (void)nk_automode_on_sleep_start_async();
    } else {
        nk_android_accel_request_stop();
    }
    return result;
}

static bool contains(const SDL_FRect *button, float x, float y) {
    return x >= button->x && x < button->x + button->w && y >= button->y &&
           y < button->y + button->h;
}

/* SDLのAndroidダイアログはJNIのModified UTF-8を使う。補助文字はサロゲート対へ変換する。 */
static nk_result dialog_encoding(const char *source, char *out, size_t capacity) {
    size_t used = 0;
    const char *cursor = source;
    while (*cursor != '\0') {
        const char *begin = cursor;
        Uint32 code = SDL_StepUTF8(&cursor, NULL);
        size_t count = (size_t)(cursor - begin);
        if (code == 0xfffd && !(count == 3 && memcmp(begin, "\xef\xbf\xbd", 3) == 0)) {
            return NK_ERROR_FORMAT;
        }
        size_t needed = code > 0xffff ? 6 : count;
        if (needed >= capacity - used) {
            return NK_ERROR_FORMAT;
        }
        if (code <= 0xffff) {
            memcpy(out + used, begin, count);
            used += count;
        } else {
            Uint32 value = code - 0x10000;
            Uint32 units[] = {0xd800 + (value >> 10), 0xdc00 + (value & 0x3ff)};
            for (size_t i = 0; i < 2; ++i) {
                out[used++] = (char)(0xe0 | (units[i] >> 12));
                out[used++] = (char)(0x80 | ((units[i] >> 6) & 0x3f));
                out[used++] = (char)(0x80 | (units[i] & 0x3f));
            }
        }
    }
    out[used] = '\0';
    return NK_OK;
}

static nk_result show_dialog(const SDL_MessageBoxData *dialog, int *selected) {
    char title[NK_APP_RESULT_PAGE_CAPACITY];
    char message[NK_APP_RESULT_PAGE_CAPACITY * 2];
    nk_result result = dialog_encoding(dialog->title, title, sizeof(title));
    if (result == NK_OK) {
        result = dialog_encoding(dialog->message, message, sizeof(message));
    }
    if (result != NK_OK) {
        return result;
    }
    SDL_MessageBoxData converted = *dialog;
    converted.title = title;
    converted.message = message;
    return SDL_ShowMessageBox(&converted, selected) ? NK_OK : NK_ERROR_IO;
}

static int64_t dialog_now(void) {
    SDL_Time now;
    return SDL_GetCurrentTime(&now) && now >= 0 ? (int64_t)(now / 1000000) : -1;
}

/* shown_msは最初に表示できたページの開始時刻。後続ページ失敗時も表示済みの事実を残す。 */
static nk_result show_pages(SDL_Window *window, const char *title, const char *text,
                            const char *last_action, int *out_choice, int64_t *shown_ms) {
    size_t page = 0;
    *shown_ms = -1;
    *out_choice = 0;
    for (;;) {
        char body[NK_APP_RESULT_PAGE_CAPACITY];
        char heading[96];
        int more = 0;
        nk_result result = nk_app_result_text_page(text, page, body, sizeof(body), &more);
        if (result != NK_OK) {
            return result;
        }
        int length = snprintf(heading, sizeof(heading), "%s (%zu)", title, page + 1);
        if (length < 0 || (size_t)length >= sizeof(heading)) {
            return NK_ERROR_FORMAT;
        }
        SDL_MessageBoxButtonData buttons[3] = {
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "閉じる"}};
        int count = 1;
        if (page != 0) {
            buttons[count++] = (SDL_MessageBoxButtonData){0, 1, "前へ"};
        }
        if (more) {
            buttons[count++] = (SDL_MessageBoxButtonData){0, 2, "次へ"};
        } else {
            buttons[count++] = (SDL_MessageBoxButtonData){0, 3, last_action};
        }
        const SDL_MessageBoxData dialog = {
            SDL_MESSAGEBOX_INFORMATION, window, heading, body, count, buttons, NULL};
        int selected = 0;
        int64_t opened = dialog_now();
        result = show_dialog(&dialog, &selected);
        if (result != NK_OK) {
            return result;
        }
        if (*shown_ms < 0) {
            *shown_ms = opened;
        }
        if (selected == 1 && page != 0) {
            --page;
        } else if (selected == 2 && more) {
            ++page;
        } else {
            *out_choice = selected;
            return NK_OK;
        }
    }
}

static nk_result show_feedback(nk_data *data, SDL_Window *window,
                               const nk_app_night_analysis *analysis,
                               const nk_app_generated_feedback *feedback) {
    if (feedback->selection.list_count > NK_FB_LIST_CAPACITY) {
        return NK_ERROR_FORMAT;
    }
    /* flowは分析とフィードバックに同じ生成時刻を渡す。 */
    const nk_feedback_advice *cards[NK_FB_LIST_CAPACITY + 1];
    size_t count = 0;
    if (feedback->selection.home.rule != NK_FB_RULE_NONE) {
        cards[count++] = &feedback->home;
    }
    for (size_t i = 0; i < feedback->selection.list_count; ++i) {
        const nk_feedback_advice *card = &feedback->list[i];
        size_t existing = 0;
        while (existing < count && cards[existing]->message.rule != card->message.rule) {
            ++existing;
        }
        if (existing == count) {
            cards[count++] = card;
        }
    }
    size_t index = 0;
    for (;;) {
        size_t tried = 0;
        while (tried < count) {
            int allowed = 0;
            nk_result result =
                nk_data_feedback_can_show(data, analysis->session_id, cards[index]->message.rule,
                                          analysis->computed_ms, &allowed);
            if (result != NK_OK) {
                return result;
            }
            if (allowed) {
                break;
            }
            index = (index + 1) % count;
            ++tried;
        }
        if (tried == count) {
            char text[128];
            int remaining = feedback->selection.nights_until_advice;
            int length =
                remaining > 0
                    ? snprintf(text, sizeof(text),
                               "あと%d夜分の記録がそろうと、振り返りを表示します。", remaining)
                    : snprintf(text, sizeof(text), "表示するフィードバックはありません。");
            if (length < 0 || (size_t)length >= sizeof(text)) {
                return NK_ERROR_FORMAT;
            }
            const SDL_MessageBoxButtonData button = {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0,
                                                     "戻る"};
            const SDL_MessageBoxData dialog = {
                SDL_MESSAGEBOX_INFORMATION, window, "フィードバック", text, 1, &button, NULL};
            int selected = 0;
            return show_dialog(&dialog, &selected);
        }
        char selector[512];
        int length = snprintf(selector, sizeof(selector), "%zu / %zu\n%s", index + 1, count,
                              cards[index]->message.title);
        if (length < 0 || (size_t)length >= sizeof(selector)) {
            return NK_ERROR_FORMAT;
        }
        const SDL_MessageBoxButtonData buttons[] = {
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "戻る"},
            {0, 1, "本文"},
            {0, 2, "次の候補"}};
        const SDL_MessageBoxData dialog = {SDL_MESSAGEBOX_INFORMATION,
                                           window,
                                           "フィードバック",
                                           selector,
                                           count > 1 ? 3 : 2,
                                           buttons,
                                           NULL};
        int selected = 0;
        nk_result result = show_dialog(&dialog, &selected);
        if (result != NK_OK || selected == 0) {
            return result;
        }
        if (selected == 2) {
            index = (index + 1) % count;
            continue;
        }
        if (selected != 1) {
            return NK_OK;
        }
        char text[NK_APP_RESULT_TEXT_CAPACITY];
        result = nk_app_format_feedback(cards[index], text, sizeof(text));
        if (result != NK_OK) {
            return result;
        }
        int choice = 0;
        int64_t shown_ms;
        result = show_pages(window, "フィードバック", text, "非表示", &choice, &shown_ms);
        if (shown_ms >= 0) {
            nk_result marked = nk_data_feedback_mark_current(
                data, analysis->session_id, cards[index]->message.rule, analysis->computed_ms,
                NK_DATA_FEEDBACK_SHOWN, shown_ms);
            if (marked != NK_OK) {
                return marked;
            }
        } else if (result == NK_OK) {
            return NK_ERROR_IO;
        }
        if (result != NK_OK) {
            return result;
        }
        if (choice == 3) {
            result = nk_data_feedback_mark_current(
                data, analysis->session_id, cards[index]->message.rule, analysis->computed_ms,
                NK_DATA_FEEDBACK_CLOSED, dialog_now());
            if (result != NK_OK) {
                return result;
            }
        }
    }
}

static nk_result result_action(nk_data *data, SDL_Renderer *renderer) {
    if (data == NULL || !analysis_succeeded()) {
        return NK_ERROR_ARGUMENT;
    }
    const nk_app_night_analysis *analysis = NULL;
    const nk_app_generated_feedback *feedback = NULL;
    nk_result result = nk_android_analysis_flow_results(analysis_flow, &analysis, &feedback);
    if (result != NK_OK) {
        return result;
    }
    char text[NK_APP_RESULT_TEXT_CAPACITY];
    result = nk_app_format_night_result(analysis, text, sizeof(text));
    if (result != NK_OK) {
        return result;
    }
    int choice = 0;
    int64_t shown_ms;
    SDL_Window *window = SDL_GetRenderWindow(renderer);
    result = show_pages(window, "計測結果", text, "アドバイス", &choice, &shown_ms);
    if (result == NK_OK && choice == 3) {
        result = show_feedback(data, window, analysis, feedback);
    }
    return result;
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
        if (result == NK_OK) {
            /* ADR-0009 動作 4: アラームより前に「起きた」を押したら、その時点でカーテンを開ける */
            (void)nk_automode_on_wake_up_async();
        }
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
    } else if (analysis_succeeded() && contains(&retry_button, event.button.x, event.button.y)) {
        result = result_action(data, renderer);
        action_status = result == NK_OK ? "Results viewed" : "Result display failed; check log";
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
        (analysis_failed() && !draw_button(renderer, &retry_button, "RETRY analysis")) ||
        (analysis_succeeded() && !draw_button(renderer, &retry_button, "RESULTS"))) {
        return NK_ERROR_IO;
    }
    return NK_OK;
}

nk_result nk_android_night_ui_start_recording(nk_data *data) {
    return request_start(data);
}

nk_result nk_android_night_ui_retry_analysis(void) {
    if (analysis_flow == NULL) {
        return NK_ERROR_IO;
    }
    int64_t now_ms = 0;
    int tz_min = 0;
    nk_result result = analysis_time(&now_ms, &tz_min);
    if (result != NK_OK) {
        return result;
    }
    return nk_android_analysis_flow_retry(analysis_flow, now_ms, tz_min);
}

nk_result nk_android_night_ui_analysis_status(nk_app_job_status *out_status) {
    if (out_status == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (analysis_flow == NULL) {
        *out_status = (nk_app_job_status){0};
        return NK_ERROR_IO;
    }
    return nk_android_analysis_flow_status(analysis_flow, out_status);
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
