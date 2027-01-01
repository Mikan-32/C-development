#ifndef NK_WIDGETS_H
#define NK_WIDGETS_H

#include "curtain.h"
#include "nk_ui_store.h"

/* ---------------------------------------------------------------- UX-7 部品（4
 * 種） */

/* 帯・注意の行のトーン（赤は絶対に使わず、オレンジ NK_SERIOUS まで：UX-7 /
 * UX-8） */
typedef enum nk_banner_tone {
    NK_BANNER_PROGRESS = 0, /* 途中状態（保存中・分析中）：くるくる＋NK_SERIES */
    NK_BANNER_INFO,         /* 情報・控えめな案内 */
    NK_BANNER_WARN,         /* 注意・未確認（黄：NK_WARN） */
    NK_BANNER_SERIOUS       /* 失敗・不足・重要な許可不足（オレンジ：NK_SERIOUS） */
} nk_banner_tone;

typedef struct nk_banner_config {
    nk_banner_tone tone;
    const char *title;       /* 1 行目：何が起きたか */
    const char *body;        /* 2 行目：補足（任意） */
    const char *action_text; /* 次の行動（任意） */
    bool action_is_button;   /* true=押せるボタン、false=文のみ（AI-2 3.3） */
    lv_event_cb_t on_action; /* ボタン押下コールバック（任意） */
    void *user_data;
    lv_event_cb_t on_dismiss; /* 明示的確認用の閉じるコールバック（任意） */
} nk_banner_config;

/* 1. nk_banner: 状態の帯（画面上部に 1 つだけ。アイコン/くるくる＋2
 * 行の文＋次の行動） */
lv_obj_t *nk_banner_create(lv_obj_t *parent, const nk_banner_config *cfg);
/* 既存呼び出し互換の簡易ラッパー */
lv_obj_t *nk_banner(lv_obj_t *parent, const char *text, bool warn);

/* 2. nk_hypnogram: 睡眠段階の帯（LG-01 概要 / LG-02
 * 詳細・欠損点線枠＋イベント印） */
lv_obj_t *nk_hypnogram_band(lv_obj_t *parent, const nk_sleep_record *rec);
lv_obj_t *nk_hypnogram_detail(lv_obj_t *parent, const nk_sleep_record *rec);

/* 3. nk_rhythm: 就寝〜起床時刻のリズム帯グラフ（UX-4 1章 #5） */
lv_obj_t *nk_rhythm(lv_obj_t *parent, const nk_sleep_record *const *week_days, int day_count);

/* 4. nk_advice_card: AIフィードバック・アドバイスカード（UX-3 #7 / UX-4 #6） */
lv_obj_t *nk_advice_card(lv_obj_t *parent, const char *caption, const char *text,
                         bool show_all_link);

/* サブ画面・モーダル表示（ST-03 / AD-01 / NT-04 / ST-02 / ST-04 / 気分記録 /
 * 削除確認） */
lv_obj_t *nk_modal_create(
    const char *title); // 既存の戻る操作で閉じられるモーダルを作り、部品を置くパネルを返す。

/* 2. nk_notice_row:
 * 注意の行（カードの中・横並び：電池、マイク、通知、全画面通知） */
typedef struct nk_notice_row_config {
    nk_banner_tone tone;
    const char *title;
    const char *body;
    const char *action_text; /* 許可・設定へ進むボタン文言（不要なら NULL） */
    lv_event_cb_t on_action;
    void *user_data;
} nk_notice_row_config;

lv_obj_t *nk_notice_row(lv_obj_t *parent, const nk_notice_row_config *cfg);

/* 3. nk_op_result: 操作結果の 4 状態（依頼中・成功確認済み・失敗・未確認 +
 * 待機） */
typedef enum nk_op_result_state {
    NK_OP_RESULT_IDLE = 0,
    NK_OP_RESULT_PENDING,    /* 依頼中（くるくる） */
    NK_OP_RESULT_OK,         /* 成功（確認済み・控えめなチェック） */
    NK_OP_RESULT_FAILED,     /* 失敗（オレンジ：NK_SERIOUS） */
    NK_OP_RESULT_UNCONFIRMED /* 未確認（黄：NK_WARN） */
} nk_op_result_state;

typedef struct nk_op_result_config {
    nk_op_result_state state;
    bool accepted;                /* PENDING 中に命令受付済みか（「動いています」表示） */
    const char *message;          /* 結果の文言 */
    const char *primary_btn_text; /* 失敗:「もう一度」/ 未確認:「状態を確かめる」 */
    lv_event_cb_t on_primary;
    void *primary_data;
    const char *secondary_btn_text; /* 失敗:「接続を確かめる」 */
    lv_event_cb_t on_secondary;
    void *secondary_data;
} nk_op_result_config;

lv_obj_t *nk_op_result(lv_obj_t *parent, const nk_op_result_config *cfg);

/* 4. nk_empty: データなし（説明カード / 1 行。オレンジの帯は使わない） */
typedef enum nk_empty_style {
    NK_EMPTY_CARD = 0, /* ST-EMPTY-FIRST：イラスト＋見出し＋説明＋主ボタン */
    NK_EMPTY_INLINE    /* ST-EMPTY-DAY / ST-NOT-ENOUGH-NIGHTS：事実を 1 行で短く */
} nk_empty_style;

typedef struct nk_empty_config {
    nk_empty_style style;
    const char *title;
    const char *body;
    const char *action_text;
    lv_event_cb_t on_action;
    void *user_data;
} nk_empty_config;

lv_obj_t *nk_empty(lv_obj_t *parent, const nk_empty_config *cfg);

/* ----------------------------------------------------------------
 * 睡眠グラフ・カード部品 */

/* nk_hypnogram: 睡眠段階の帯（LG-01 概要 / LG-02 詳細・欠損斜線＋イベント印）
 */
lv_obj_t *nk_hypnogram_band(lv_obj_t *parent, const nk_sleep_record *rec);
lv_obj_t *nk_hypnogram_detail(lv_obj_t *parent, const nk_sleep_record *rec);

/* nk_rhythm: 就寝〜起床時刻のリズム帯グラフ（UX-4 1章 #5） */
lv_obj_t *nk_rhythm(lv_obj_t *parent, const nk_sleep_record *const *week_days, int day_count);

/* nk_advice_card: AIフィードバック・アドバイスカード（UX-3 #7 / UX-4 #6） */
lv_obj_t *nk_advice_card(lv_obj_t *parent, const char *caption, const char *text,
                         bool show_all_link);

/* ----------------------------------------------------------------
 * サブ画面・モーダル */
// モーダルを作り、内容を配置するパネルを返す。既存の戻る操作で閉じられる。
lv_obj_t *nk_modal_create(const char *title);
void nk_modal_close(void);
bool nk_modal_is_open(void);
void nk_open_help_st03(void);
void nk_open_advice_list_ad01(const nk_sleep_record *rec);
void nk_open_morning_summary_nt04(void);
void nk_open_mood_picker(void);
void nk_open_delete_confirm(void);
void nk_open_privacy_modal(void);
void nk_open_license_modal(void);
void nk_open_gap_reasons_modal(const nk_sleep_record *rec);
void nk_open_placement_check_modal(void);
void nk_open_auto_pause_guide_modal(const char *reason);

#endif /* NK_WIDGETS_H */
