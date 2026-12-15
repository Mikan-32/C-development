/*
 * 画面（LVGL）：改訂版の画面図（UX-1・3・4・5）に合わせた構成
 */
#ifndef NK_UI_H
#define NK_UI_H

#include <stdbool.h>
#include <stdint.h>

typedef enum nk_ui_screen {
    NK_UI_HOME,            /* HM-01 ホーム */
    NK_UI_RECORD_DAY,      /* LG-01 睡眠記録（日） */
    NK_UI_RECORD_WEEK,     /* LG-01 睡眠記録（週） */
    NK_UI_RECORD_DETAIL,   /* LG-02 日別の詳細 */
    NK_UI_NIGHT,           /* NT-01 睡眠モード */
    NK_UI_TRACKING,        /* NT-02 計測中 */
    NK_UI_ALARM_SETTINGS,  /* アラームの設定（許可・曜日） */
    NK_UI_SETTINGS,        /* ST-01 設定 */
    NK_UI_BEDROOM,         /* BR-01 寝室（設定の中） */
    NK_UI_CURTAIN_CONNECT, /* BR-02 カーテンをつなぐ */
    NK_UI_AUTOMODE_SETUP,  /* BR-03 自動モードを有効にする */
    NK_UI_DEBUG,           /* PC デバッグ設定（ADR-0011） */
    NK_UI_SCREEN_COUNT
} nk_ui_screen;

/* 表示先（lv_display）を作り、nk_theme_init を呼んだあとで呼ぶ。ホームを開く */
void nk_ui_init(void);
void nk_ui_deinit(void);

void nk_ui_open(nk_ui_screen screen);
nk_ui_screen nk_ui_current(void);

/* 現在の画面を再描画する（イベント受信時など） */
void nk_ui_refresh(void);

/* 睡眠記録ストアを DB から再読み込みする */
void nk_ui_reload_store(void);

/* SDL イベントループから呼ぶ。コンポーネントからの状態通知を受け取り画面を更新する */
bool nk_ui_handle_sdl_event(const void *sdl_event);

/* 一つ上の画面へ戻る（日別の詳細→睡眠記録、寝室→設定、カーテン接続→寝室等）。戻る先がなければ false
 */
bool nk_ui_back(void);

/* 画面を上下にずらす（マウスのホイール用） */
void nk_ui_scroll_by(int32_t dy);

/* ノッチ・ステータスバー・ナビゲーションバーを避けるための安全領域（実 px）を設定・取得する */
void nk_ui_set_safe_insets(int32_t top_px, int32_t bottom_px, int32_t left_px, int32_t right_px);
void nk_ui_get_safe_insets(int32_t *top_px, int32_t *bottom_px, int32_t *left_px,
                           int32_t *right_px);

/* テキスト入力欄のフォーカス状態に応じてプラットフォーム側 IME を開閉するためのハンドラ */
typedef void (*nk_ui_text_input_cb)(bool active, void *userdata);
void nk_ui_set_text_input_handler(nk_ui_text_input_cb cb, void *userdata);
void nk_ui_notify_text_input(bool active);

#endif /* NK_UI_H */
