#include "ui_agreement.h"

#include "data_consent.h"
#include "lvgl.h"
#include "nk_theme.h"
#include "ui_internal.h"

static lv_obj_t *s_screen_obj = NULL;
static lv_obj_t *s_next_btn = NULL;
static lv_obj_t *s_agree_checkbox = NULL;
static lv_obj_t *s_save_error = NULL;
static nk_ui_agreement_on_next_cb s_on_next_cb = NULL;

static void on_checkbox_changed(lv_event_t *e) {
    lv_obj_t *cb = lv_event_get_target_obj(e);
    bool is_checked = lv_obj_has_state(cb, LV_STATE_CHECKED);

    if (is_checked) {
        lv_obj_remove_state(s_next_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(s_next_btn, LV_OPA_COVER, 0);
    } else {
        lv_obj_add_state(s_next_btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(s_next_btn, LV_OPA_40, 0);
    }
}

static void on_next_clicked(lv_event_t *e) {
    (void)e;
    if (!nk_ui_agreement_is_checked() ||
        !nk_data_consent_set_agreed(true, NK_DATA_CONSENT_CURRENT_VERSION)) {
        if (s_save_error != NULL) {
            lv_label_set_text(s_save_error, "同意を保存できませんでした。もう一度お試しください。");
        }
        return;
    }
    if (s_on_next_cb != NULL) {
        s_on_next_cb();
    }
}

void nk_ui_agreement_create(nk_ui_agreement_on_next_cb on_next, bool is_reagreement) {
    s_on_next_cb = on_next;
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

    // ステップ表示 (ON-02: Step 1/2)
    nk_text(s_screen_obj, "Step 1 / 2", NK_FS_SMALL, true, NK_BRAND);

    // タイトル
    nk_wrap_text(s_screen_obj,
                 is_reagreement ? "利用規約の更新（再同意）" : "利用規約・プライバシーポリシー",
                 NK_FS_HEAD, true, NK_INK);

    // 説明カード
    lv_obj_t *card = nk_card(s_screen_obj);
    const char *body_text =
        is_reagreement ? "利用規約が更新されました。\n"
                         "引き続きねむのきをご利用いただくには、再度同意してください。"
                       : "ねむのきは、お使いのデバイス上で睡眠中の動きと音を解析します。\n"
                         "生の音声はアップロードされません。内容を確認のうえ同意してください。";
    nk_wrap_text(card, body_text, NK_FS_BODY, false, NK_INK_2);

    // チェックボックス
    lv_obj_t *cb_card = nk_card(s_screen_obj);
    s_agree_checkbox = lv_checkbox_create(cb_card);
    lv_checkbox_set_text(s_agree_checkbox, "利用規約とプライバシーポリシーに同意する (v1)");
    lv_obj_set_width(s_agree_checkbox, LV_PCT(100));
    lv_obj_set_style_text_font(s_agree_checkbox, nk_font(NK_FS_BODY, true), 0);
    lv_obj_set_style_text_color(s_agree_checkbox, NK_INK, 0);
    lv_obj_set_style_pad_column(s_agree_checkbox, nk_px(12), 0);
    lv_obj_add_event_cb(s_agree_checkbox, on_checkbox_changed, LV_EVENT_VALUE_CHANGED, NULL);

    lv_obj_t *spacer = lv_obj_create(s_screen_obj);
    lv_obj_remove_style_all(spacer);
    lv_obj_set_width(spacer, LV_PCT(100));
    lv_obj_set_flex_grow(spacer, 1);

    s_save_error = nk_wrap_text(s_screen_obj, "", NK_FS_SMALL, true, NK_SERIOUS);

    // 「同意して次へ」ボタン
    s_next_btn = nk_button(s_screen_obj, "同意して次へ", true);
    lv_obj_add_state(s_next_btn, LV_STATE_DISABLED);
    lv_obj_set_style_opa(s_next_btn, LV_OPA_40, 0);
    lv_obj_add_event_cb(s_next_btn, on_next_clicked, LV_EVENT_CLICKED, NULL);

    lv_screen_load(s_screen_obj);
}

void nk_ui_agreement_destroy(void) {
    if (s_screen_obj != NULL) {
        lv_obj_delete(s_screen_obj);
        s_screen_obj = NULL;
        s_next_btn = NULL;
        s_agree_checkbox = NULL;
        s_save_error = NULL;
    }
}

bool nk_ui_agreement_is_checked(void) {
    return (s_agree_checkbox != NULL) ? lv_obj_has_state(s_agree_checkbox, LV_STATE_CHECKED)
                                      : false;
}

bool nk_ui_agreement_is_next_enabled(void) {
    return (s_next_btn != NULL) ? !lv_obj_has_state(s_next_btn, LV_STATE_DISABLED) : false;
}

void nk_ui_agreement_toggle_checkbox(void) {
    if (s_agree_checkbox == NULL) {
        return;
    }
    if (nk_ui_agreement_is_checked()) {
        lv_obj_remove_state(s_agree_checkbox, LV_STATE_CHECKED);
    } else {
        lv_obj_add_state(s_agree_checkbox, LV_STATE_CHECKED);
    }
    lv_obj_send_event(s_agree_checkbox, LV_EVENT_VALUE_CHANGED, NULL);
}

void nk_ui_agreement_click_next(void) {
    if (nk_ui_agreement_is_next_enabled()) {
        on_next_clicked(NULL);
    }
}
