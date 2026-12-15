#include "ui_privacy_settings.h"

#include "data_consent.h"
#include "data_session.h"
#include "lvgl.h"
#include "nk_theme.h"
#include "ui_internal.h"

static lv_obj_t *s_screen_obj = NULL;
static lv_obj_t *s_status_label = NULL;
static nk_ui_privacy_on_revoke_cb s_on_revoke_cb = NULL;

static void on_revoke_clicked(lv_event_t *e) {
    (void)e;
    if (!nk_data_consent_set_agreed(false, 0)) {
        if (s_status_label != NULL) {
            lv_label_set_text(s_status_label, "同意の取り消しを保存できませんでした。");
        }
        return;
    }

    if (s_status_label != NULL) {
        lv_label_set_text(s_status_label, "同意を取り消しました。\n"
                                          "新しい計測は開始できません。\n"
                                          "下のボタンから保存データを削除できます。");
    }

    if (s_on_revoke_cb != NULL) {
        s_on_revoke_cb();
    }
}

static void on_delete_all_clicked(lv_event_t *e) {
    (void)e;
    if (nk_data_session_delete_all()) {
        if (s_status_label != NULL) {
            lv_label_set_text(s_status_label, "睡眠記録を削除しました。");
        }
    } else if (s_status_label != NULL) {
        lv_label_set_text(s_status_label,
                          "削除できませんでした。\n計測が停止していることを確認してください。");
    }
}

void nk_ui_privacy_create(nk_ui_privacy_on_revoke_cb on_revoke) {
    s_on_revoke_cb = on_revoke;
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

    nk_wrap_text(s_screen_obj, "データとプライバシー (ST-02)", NK_FS_HEAD, true, NK_INK);

    lv_obj_t *card = nk_card(s_screen_obj);
    s_status_label =
        nk_wrap_text(card,
                     nk_data_consent_is_agreed() ? "状態: 同意済み (v1)\n睡眠計測は有効です。"
                                                 : "状態: 未同意（計測停止中）",
                     NK_FS_BODY, false, NK_INK_2);

    // 同意取り消しボタン
    lv_obj_t *revoke_btn = nk_button(s_screen_obj, "同意を取り消す", false);
    lv_obj_add_event_cb(revoke_btn, on_revoke_clicked, LV_EVENT_CLICKED, NULL);

    // 全データ削除ボタン
    lv_obj_t *del_btn = nk_button(s_screen_obj, "睡眠記録をすべて削除する", false);
    lv_obj_add_event_cb(del_btn, on_delete_all_clicked, LV_EVENT_CLICKED, NULL);

    lv_screen_load(s_screen_obj);
}

void nk_ui_privacy_destroy(void) {
    if (s_screen_obj != NULL) {
        lv_obj_delete(s_screen_obj);
        s_screen_obj = NULL;
        s_status_label = NULL;
    }
}

void nk_ui_privacy_click_revoke(void) {
    on_revoke_clicked(NULL);
}
