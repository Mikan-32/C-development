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
    NK_UI_ALARM_RINGING,   /* NT-03 アラーム鳴動中 */
    NK_UI_SCREEN_COUNT
} nk_ui_screen;

typedef void (*nk_ui_action_callback)(void *userdata);

typedef struct nk_ui_platform_actions {
    const char *measurement_label;
    nk_ui_action_callback open_measurement;
    nk_ui_action_callback open_data;
    void *userdata;
} nk_ui_platform_actions;

/* UI初期化後に設定する。文字列とuserdataは解除まで呼び出し元で保持する。NULLで解除。
 */
void nk_ui_set_platform_actions(const nk_ui_platform_actions *actions);

/* 表示先（lv_display）を作り、nk_theme_init を呼んだあとで呼ぶ。ホームを開く */
void nk_ui_init(void);
void nk_ui_deinit(void);

void nk_ui_open(nk_ui_screen screen);
nk_ui_screen nk_ui_current(void);

/* 状態の変化を反映するため、現在の画面を再描画する。 */
void nk_ui_refresh(void);

/* SDLイベントから状態通知を受け取り、必要に応じて画面を更新する。 */
bool nk_ui_handle_sdl_event(const void *sdl_event);

/*
 * 日別の詳細から睡眠記録、寝室から設定など、一つ上の画面へ戻る。
 * 戻る操作を処理した場合はtrue、処理しなかった場合はfalseを返す。
 */
bool nk_ui_back(void);

/* 画面を上下にずらす（マウスのホイール用） */
void nk_ui_scroll_by(int32_t dy);

#endif /* NK_UI_H */
