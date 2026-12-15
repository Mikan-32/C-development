#include "ui_permissions.h"

#include "lvgl.h"
#include "nk_theme.h"
#include "ui_internal.h"

static lv_obj_t *s_screen_obj = NULL;
static lv_obj_t *s_mic_status_label = NULL;
static lv_obj_t *s_notif_status_label = NULL;
static lv_obj_t *s_error_box = NULL;
static lv_obj_t *s_req_btn = NULL;
static lv_obj_t *s_req_btn_label = NULL;
static lv_obj_t *s_done_btn = NULL;

static nk_ui_permissions_on_done_cb s_on_done_cb = NULL;
static nk_ui_permissions_request_handler_cb s_on_request_cb = NULL;

static nk_perm_status_t s_mic_status = NK_PERM_STATUS_UNKNOWN;
static nk_perm_status_t s_notif_status = NK_PERM_STATUS_UNKNOWN;

static void refresh_ui(void) {
    if (s_screen_obj == NULL) {
        return;
    }

    // マイク権限表示（必須）
    if (s_mic_status == NK_PERM_STATUS_GRANTED) {
        lv_label_set_text(s_mic_status_label, "マイク（必須）：許可済み");
        lv_obj_set_style_text_color(s_mic_status_label, NK_GOOD, 0);
        lv_obj_set_hidden(s_error_box, true);
        lv_obj_remove_state(s_done_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(s_done_btn, LV_OPA_COVER, 0);
        lv_label_set_text(s_req_btn_label, "権限が設定されました");
    } else if (s_mic_status == NK_PERM_STATUS_DENIED) {
        lv_label_set_text(s_mic_status_label, "マイク（必須）：拒否されました");
        lv_obj_set_style_text_color(s_mic_status_label, NK_SERIOUS, 0);
        // ST-PERM-MIC 拒否時の表示（UX-1 / Issue #28 要件）
        lv_obj_set_hidden(s_error_box, false);
        lv_obj_add_state(s_done_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(s_done_btn, LV_OPA_40, 0);
        lv_label_set_text(s_req_btn_label, "権限リクエストを再試行");
    } else {
        lv_label_set_text(s_mic_status_label, "マイク（必須）：リクエストされていません");
        lv_obj_set_style_text_color(s_mic_status_label, NK_INK_2, 0);
        lv_obj_set_hidden(s_error_box, true);
        lv_obj_add_state(s_done_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(s_done_btn, LV_OPA_40, 0);
        lv_label_set_text(s_req_btn_label, "マイクと通知を許可");
    }

    // 通知権限表示（任意）
    if (s_notif_status == NK_PERM_STATUS_GRANTED) {
        lv_label_set_text(s_notif_status_label, "通知（任意）：許可済み");
        lv_obj_set_style_text_color(s_notif_status_label, NK_GOOD, 0);
    } else if (s_notif_status == NK_PERM_STATUS_DENIED) {
        lv_label_set_text(s_notif_status_label,
                          "通知（任意）：拒否されました（後で有効化できます）");
        lv_obj_set_style_text_color(s_notif_status_label, NK_WARN, 0);
    } else {
        lv_label_set_text(s_notif_status_label, "通知（任意）：リクエストされていません");
        lv_obj_set_style_text_color(s_notif_status_label, NK_INK_2, 0);
    }
}

static void on_request_clicked(lv_event_t *e) {
    (void)e;
    if (s_on_request_cb != NULL) {
        s_on_request_cb();
    } else {
        // ハンドラ未設定時のデフォルト挙動
        nk_ui_permissions_set_mic_status(NK_PERM_STATUS_GRANTED);
        nk_ui_permissions_set_notification_status(NK_PERM_STATUS_GRANTED);
    }
}

static void on_done_clicked(lv_event_t *e) {
    (void)e;
    if (nk_ui_permissions_is_done_enabled() && s_on_done_cb != NULL) {
        s_on_done_cb();
    }
}

void nk_ui_permissions_create(nk_ui_permissions_on_done_cb on_done,
                              nk_ui_permissions_request_handler_cb on_request) {
    s_on_done_cb = on_done;
    s_on_request_cb = on_request;
    s_mic_status = NK_PERM_STATUS_UNKNOWN;
    s_notif_status = NK_PERM_STATUS_UNKNOWN;

    s_screen_obj = lv_obj_create(NULL);

    int32_t top_i = 0, bot_i = 0, left_i = 0, right_i = 0;
    nk_ui_get_safe_insets(&top_i, &bot_i, &left_i, &right_i);

    lv_obj_remove_style_all(s_screen_obj);
    lv_obj_set_style_bg_color(s_screen_obj, NK_BG, 0);
    lv_obj_set_style_bg_opa(s_screen_obj, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(s_screen_obj, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(s_screen_obj, top_i + nk_px(24), 0);
    lv_obj_set_style_pad_bottom(s_screen_obj, bot_i + nk_px(24), 0);
    lv_obj_set_style_pad_left(s_screen_obj, left_i + nk_px(NK_PAGE_PAD), 0);
    lv_obj_set_style_pad_right(s_screen_obj, right_i + nk_px(NK_PAGE_PAD), 0);
    lv_obj_set_style_pad_row(s_screen_obj, nk_px(16), 0);

    nk_text(s_screen_obj, "ステップ 2 / 2", NK_FS_SMALL, true, NK_BRAND);
    nk_wrap_text(s_screen_obj, "デバイス権限", NK_FS_HEAD, true, NK_INK);

    lv_obj_t *card = nk_card(s_screen_obj);
    nk_wrap_text(card, "マイクは呼吸と睡眠段階を検出するために必要です。", NK_FS_BODY, false,
                 NK_INK_2);
    s_mic_status_label = nk_wrap_text(card, "", NK_FS_BODY, true, NK_INK_2);
    s_notif_status_label = nk_wrap_text(card, "", NK_FS_SMALL + 1, false, NK_INK_2);

    // ST-PERM-MIC 拒否時の警告コンテナ（初期は非表示）
    s_error_box = nk_card(s_screen_obj);
    lv_obj_set_style_border_width(s_error_box, nk_px(2), 0);
    lv_obj_set_style_border_color(s_error_box, NK_SERIOUS, 0);
    lv_obj_set_hidden(s_error_box, true);
    nk_wrap_text(s_error_box,
                 "[ST-PERM-MIC] マイクのアクセスが拒否されました。\n"
                 "OS設定でマイクを許可するか、以下のボタンから再試行してください。",
                 NK_FS_SMALL, true, NK_SERIOUS);

    lv_obj_t *spacer = lv_obj_create(s_screen_obj);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_width(spacer, LV_PCT(100));
    lv_obj_set_flex_grow(spacer, 1);

    // 権限リクエストボタン
    s_req_btn = nk_button(s_screen_obj, "マイクと通知を許可", false);
    s_req_btn_label = lv_obj_get_child(s_req_btn, 0);
    lv_obj_add_event_cb(s_req_btn, on_request_clicked, LV_EVENT_CLICKED, NULL);

    // 完了ボタン（マイク許可まで無効）
    s_done_btn = nk_button(s_screen_obj, "ねむのきを開始", true);
    lv_obj_add_state(s_done_btn, LV_STATE_DISABLED);
    lv_obj_set_style_opa(s_done_btn, LV_OPA_40, 0);
    lv_obj_add_event_cb(s_done_btn, on_done_clicked, LV_EVENT_CLICKED, NULL);

    refresh_ui();
    lv_screen_load(s_screen_obj);
}

void nk_ui_permissions_destroy(void) {
    if (s_screen_obj != NULL) {
        lv_obj_delete(s_screen_obj);
        s_screen_obj = NULL;
        s_mic_status_label = NULL;
        s_notif_status_label = NULL;
        s_error_box = NULL;
        s_req_btn = NULL;
        s_req_btn_label = NULL;
        s_done_btn = NULL;
    }
}

void nk_ui_permissions_set_mic_status(nk_perm_status_t status) {
    s_mic_status = status;
    refresh_ui();
}

void nk_ui_permissions_set_notification_status(nk_perm_status_t status) {
    s_notif_status = status;
    refresh_ui();
}

nk_perm_status_t nk_ui_permissions_get_mic_status(void) {
    return s_mic_status;
}

nk_perm_status_t nk_ui_permissions_get_notification_status(void) {
    return s_notif_status;
}

bool nk_ui_permissions_is_done_enabled(void) {
    return (s_done_btn != NULL) ? !lv_obj_has_state(s_done_btn, LV_STATE_DISABLED) : false;
}

bool nk_ui_permissions_is_mic_denied_shown(void) {
    return (s_error_box != NULL) ? !lv_obj_is_hidden(s_error_box) : false;
}

void nk_ui_permissions_click_request(void) {
    on_request_clicked(NULL);
}

void nk_ui_permissions_click_done(void) {
    on_done_clicked(NULL);
}
