/*
 * 画面（LVGL）：改訂版の画面図（UX-1・3・4・5）に合わせた見た目の試作
 *
 * 値はすべて固定（10月31日（土）の朝の例）。データや機器にはつながっていない
 */
#ifndef NK_UI_H
#define NK_UI_H

#include <stdbool.h>
#include <stdint.h>

typedef enum nk_ui_screen {
  NK_UI_HOME,          /* HM-01 ホーム */
  NK_UI_RECORD_DAY,    /* LG-01 睡眠記録（日） */
  NK_UI_RECORD_WEEK,   /* LG-01 睡眠記録（週） */
  NK_UI_RECORD_DETAIL, /* LG-02 日別の詳細 */
  NK_UI_NIGHT,         /* NT-01 睡眠モード */
  NK_UI_SETTINGS,      /* ST-01 設定 */
  NK_UI_BEDROOM,       /* BR-01 寝室（設定の中） */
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

/* 一つ上の画面へ戻る（日別の詳細→睡眠記録、寝室→設定）。戻る先がなければ false
 */
bool nk_ui_back(void);

/* 画面を上下にずらす（マウスのホイール用） */
void nk_ui_scroll_by(int32_t dy);

#endif /* NK_UI_H */
