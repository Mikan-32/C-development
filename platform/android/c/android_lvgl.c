#include "android_lvgl.h"

#include "android_alarm_schedule.h"
#include "nk_theme.h"
#include "nk_ui_store.h"
#include "nk_widgets.h"
#include "ui.h"
#include "ui_alarm.h"
#include "ui_alarm_ringing.h"

#include <limits.h>
#include <math.h>

#define INPUT_CAPACITY 32U

typedef struct pointer_sample {
    lv_point_t point;
    bool pressed;
} pointer_sample;

struct nk_android_lvgl {
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    uint32_t *pixels;
    void *font;
    lv_display_t *display;
    lv_indev_t *pointer;
    pointer_sample input[INPUT_CAPACITY];
    pointer_sample current;
    unsigned int head;
    unsigned int count;
    bool mouse_down;
    bool dirty;
    bool check_requested;
    bool lvgl_ready;
    bool theme_ready;
    bool ui_ready;
    bool alarm_checked;
    bool alarm_refresh;
    bool alarm_schedule_paused;
    nk_alarm_settings alarm_seen;
};

static nk_android_lvgl *s_active;

/* 設定の各値を比べ、保存した設定が変わったかを調べる。 */
static bool same_alarm_settings(const nk_alarm_settings *a, const nk_alarm_settings *b) {
    return a->weekday.enabled == b->weekday.enabled && a->weekday.hour == b->weekday.hour &&
           a->weekday.minute == b->weekday.minute && a->weekend.enabled == b->weekend.enabled &&
           a->weekend.hour == b->weekend.hour && a->weekend.minute == b->weekend.minute &&
           a->snooze_min == b->snooze_min && a->max_count == b->max_count;
}

/* 起動・設定変更・画面復帰で予約を更新し、保存とは別の結果として表示する。 */
static void update_alarm_schedule(nk_android_lvgl *ui) {
    // 鳴動中・スヌーズ待ち・予約の取り消し処理中は通常予約を更新しない。
    if (ui->alarm_schedule_paused || nk_ui_alarm_ringing_is_active())
        return;
    nk_alarm_settings settings = nk_ui_alarm_get_settings();
    if (ui->alarm_checked && !ui->alarm_refresh && same_alarm_settings(&settings, &ui->alarm_seen))
        return;
    ui->alarm_seen = settings;
    ui->alarm_checked = true;
    ui->alarm_refresh = false;
    nk_alarm_next next;
    nk_result result = nk_android_alarm_apply(&settings, &next);
    if (result == NK_ERROR_NOT_RUNNING)
        nk_ui_alarm_set_schedule_status("予約更新は日時変換の接続待ちです。");
    else if (result == NK_ERROR_PERMISSION_REQUIRED)
        nk_ui_alarm_set_schedule_status(
            "予約を更新できません。正確なアラームと通知の許可を確認してください。");
    else if (result != NK_OK)
        nk_ui_alarm_set_schedule_status(
            "予約を更新できませんでした。以前の予約が残っている場合があります。");
    else if (!next.enabled)
        nk_ui_alarm_set_schedule_status("アラームの予約はありません。");
    else
        nk_ui_alarm_set_schedule_status("次回のアラームを予約しました。");
}

/* LVGLへ、SDLと同じ基準の経過ミリ秒を渡す。 */
static uint32_t tick_ms(void) {
    return (uint32_t)SDL_GetTicks();
}

/* 描画完了を知らせ、画面全体をSDLへ渡せる状態になったら更新を要求する。 */
static void flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *pixels) {
    (void)area;
    (void)pixels;
    nk_android_lvgl *ui = lv_display_get_user_data(display);
    if (ui != NULL && lv_display_flush_is_last(display))
        ui->dirty = true;
    lv_display_flush_ready(display);
}

/* 押す・離すを順に読み取り、同じフレーム内の短いタップも取りこぼさない。 */
static void pointer_read(lv_indev_t *pointer, lv_indev_data_t *data) {
    nk_android_lvgl *ui = lv_indev_get_user_data(pointer);
    if (ui->count > 0) {
        ui->current = ui->input[ui->head];
        ui->head = (ui->head + 1U) % INPUT_CAPACITY;
        --ui->count;
    }
    data->point = ui->current.point;
    data->state = ui->current.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    data->continue_reading = ui->count > 0;
}

/* 計測やデータ管理の確認画面へ移る要求だけを記録する。 */
static void request_check_screen(void *userdata) {
    nk_android_lvgl *ui = userdata;
    ui->check_requested = true;
}

/* 背景移行や画面切り替えで、古い押下を次の画面へ持ち越さないようにする。 */
void nk_android_lvgl_reset_input(nk_android_lvgl *ui) {
    if (ui == NULL)
        return;
    ui->head = 0;
    ui->count = 0;
    ui->mouse_down = false;
    ui->current.pressed = false;
    if (ui->pointer != NULL) {
        lv_indev_reset(ui->pointer, NULL);
        lv_timer_ready(lv_indev_get_read_timer(ui->pointer));
    }
}

/* 入力を順番に保存する。過剰な入力では押下を解除して、古い操作を捨てる。 */
static void queue_sample(nk_android_lvgl *ui, float x, float y, bool pressed) {
    if (ui->count == INPUT_CAPACITY) {
        nk_android_lvgl_reset_input(ui);
        return;
    }
    unsigned int tail = (ui->head + ui->count) % INPUT_CAPACITY;
    ui->input[tail] = (pointer_sample){{(int32_t)x, (int32_t)y}, pressed};
    ++ui->count;
    lv_timer_ready(lv_indev_get_read_timer(ui->pointer));
}

/* モード変更・復帰後に、共有UIの座標系と描画を有効にする。 */
nk_result nk_android_lvgl_activate(nk_android_lvgl *ui) {
    if (ui == NULL)
        return NK_ERROR_ARGUMENT;
    if (!SDL_SetRenderLogicalPresentation(ui->renderer, NK_ANDROID_UI_WIDTH, NK_ANDROID_UI_HEIGHT,
                                          SDL_LOGICAL_PRESENTATION_LETTERBOX))
        return NK_ERROR_IO;
    nk_android_lvgl_reset_input(ui);
    ui->alarm_refresh = true;
    ui->dirty = true;
    return NK_OK;
}

/* SDLとDBを借りて、共有UI・フォント・タッチ入力の橋渡しを作る。 */
nk_result nk_android_lvgl_create(SDL_Renderer *renderer, nk_data *data, const char *font_path,
                                 nk_android_lvgl **out_ui) {
    if (out_ui == NULL)
        return NK_ERROR_ARGUMENT;
    *out_ui = NULL;
    if (renderer == NULL || data == NULL || font_path == NULL || font_path[0] == '\0')
        return NK_ERROR_ARGUMENT;
    if (s_active != NULL)
        return NK_ERROR_ALREADY_RUNNING;

    nk_android_lvgl *ui = SDL_calloc(1, sizeof(*ui));
    if (ui == NULL)
        return NK_ERROR_MEMORY;
    ui->renderer = renderer;
    size_t font_size = 0;
    ui->font = SDL_LoadFile(font_path, &font_size);
    nk_result result = NK_ERROR_IO;
    if (ui->font == NULL || font_size == 0)
        goto failed;
    ui->pixels =
        SDL_calloc((size_t)NK_ANDROID_UI_WIDTH * NK_ANDROID_UI_HEIGHT, sizeof(*ui->pixels));
    if (ui->pixels == NULL) {
        result = NK_ERROR_MEMORY;
        goto failed;
    }
    ui->texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING,
                                    NK_ANDROID_UI_WIDTH, NK_ANDROID_UI_HEIGHT);
    if (ui->texture == NULL)
        goto failed;

    lv_init();
    ui->lvgl_ready = true;
    s_active = ui;
    lv_tick_set_cb(tick_ms);
    ui->display = lv_display_create(NK_ANDROID_UI_WIDTH, NK_ANDROID_UI_HEIGHT);
    if (ui->display == NULL) {
        result = NK_ERROR_MEMORY;
        goto failed;
    }
    lv_display_set_user_data(ui->display, ui);
    lv_display_set_color_format(ui->display, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(
        ui->display, ui->pixels, NULL,
        (uint32_t)(sizeof(*ui->pixels) * NK_ANDROID_UI_WIDTH * NK_ANDROID_UI_HEIGHT),
        LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(ui->display, flush_cb);
    nk_theme_init(ui->font, font_size, NULL, 0);
    ui->theme_ready = true;
    ui->pointer = lv_indev_create();
    if (ui->pointer == NULL) {
        result = NK_ERROR_MEMORY;
        goto failed;
    }
    lv_indev_set_type(ui->pointer, LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(ui->pointer, ui->display);
    lv_indev_set_user_data(ui->pointer, ui);
    lv_indev_set_read_cb(ui->pointer, pointer_read);
    nk_ui_store_init();
    nk_ui_init();
    ui->ui_ready = true;
    result = nk_ui_alarm_attach_database(data);
    if (result != NK_OK)
        goto failed;
    const nk_ui_platform_actions actions = {"計測・結果を開く", request_check_screen,
                                            request_check_screen, ui};
    nk_ui_set_platform_actions(&actions);
    result = nk_android_lvgl_activate(ui);
    if (result != NK_OK)
        goto failed;
    *out_ui = ui;
    return NK_OK;

failed:
    nk_android_lvgl_destroy(ui);
    return result;
}

/* 物理座標を共有UIの座標へ変換し、必要な入力だけをLVGLへ渡す。 */
nk_result nk_android_lvgl_event(nk_android_lvgl *ui, const SDL_Event *input) {
    if (ui == NULL || input == NULL)
        return NK_ERROR_ARGUMENT;
    if (input->type == SDL_EVENT_WINDOW_FOCUS_LOST ||
        input->type == SDL_EVENT_WILL_ENTER_BACKGROUND) {
        nk_android_lvgl_reset_input(ui);
        return NK_OK;
    }
    if (input->type == SDL_EVENT_WINDOW_EXPOSED || input->type == SDL_EVENT_WINDOW_RESIZED ||
        input->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
        ui->dirty = true;
        return NK_OK;
    }
    if (input->type == SDL_EVENT_MOUSE_WHEEL) {
        if (!nk_modal_is_open() && isfinite(input->wheel.y) &&
            (double)input->wheel.y * 40.0 >= INT32_MIN &&
            (double)input->wheel.y * 40.0 <= INT32_MAX)
            nk_ui_scroll_by((int32_t)((double)input->wheel.y * 40.0));
        return NK_OK;
    }
    bool button =
        input->type == SDL_EVENT_MOUSE_BUTTON_DOWN || input->type == SDL_EVENT_MOUSE_BUTTON_UP;
    if ((!button && input->type != SDL_EVENT_MOUSE_MOTION) ||
        (button && input->button.button != SDL_BUTTON_LEFT))
        return NK_OK;
    SDL_Event event = *input;
    if (!SDL_ConvertEventToRenderCoordinates(ui->renderer, &event))
        return NK_ERROR_IO;
    float x = button ? event.button.x : event.motion.x;
    float y = button ? event.button.y : event.motion.y;
    if (!isfinite(x) || !isfinite(y) || (double)x < INT32_MIN || (double)x > INT32_MAX ||
        (double)y < INT32_MIN || (double)y > INT32_MAX)
        return NK_ERROR_ARGUMENT;
    if (input->type == SDL_EVENT_MOUSE_BUTTON_DOWN)
        ui->mouse_down = true;
    else if (input->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (!ui->mouse_down)
            return NK_OK;
        ui->mouse_down = false;
    }
    queue_sample(ui, x, y, ui->mouse_down);
    return NK_OK;
}

/* LVGLを更新し、変化したフレームだけをSDLのテクスチャへ転送して表示する。 */
nk_result nk_android_lvgl_draw(nk_android_lvgl *ui) {
    if (ui == NULL)
        return NK_ERROR_ARGUMENT;
    update_alarm_schedule(ui);
    (void)lv_timer_handler();
    if (!ui->dirty)
        return NK_OK;
    if (!SDL_UpdateTexture(ui->texture, NULL, ui->pixels,
                           NK_ANDROID_UI_WIDTH * (int)sizeof(*ui->pixels)) ||
        !SDL_SetRenderDrawColor(ui->renderer, 14, 19, 48, 255) || !SDL_RenderClear(ui->renderer) ||
        !SDL_RenderTexture(ui->renderer, ui->texture, NULL, NULL) ||
        !SDL_RenderPresent(ui->renderer))
        return NK_ERROR_IO;
    ui->dirty = false;
    return NK_OK;
}

/* 画面切り替え要求を取り出し、同じ要求を重複して使わないようにする。 */
bool nk_android_lvgl_take_check_request(nk_android_lvgl *ui) {
    if (ui == NULL)
        return false;
    bool requested = ui->check_requested;
    ui->check_requested = false;
    return requested;
}

/* 所有するUIと描画資源だけを解放し、借りたDBとrendererは残す。 */
void nk_android_lvgl_destroy(nk_android_lvgl *ui) {
    if (ui == NULL)
        return;
    if (ui->ui_ready)
        nk_ui_deinit();
    if (ui->theme_ready)
        nk_theme_deinit();
    if (ui->lvgl_ready)
        lv_deinit();
    SDL_DestroyTexture(ui->texture);
    SDL_free(ui->pixels);
    SDL_free(ui->font);
    if (s_active == ui)
        s_active = NULL;
    SDL_free(ui);
}

// 通常予約の更新を一時停止し、解除時には改めて更新を要求する。
void nk_android_lvgl_pause_alarm_schedule(nk_android_lvgl *ui, bool paused) {
    if (ui == NULL || ui->alarm_schedule_paused == paused)
        return;

    ui->alarm_schedule_paused = paused;

    if (!paused)
        ui->alarm_refresh = true;
}
