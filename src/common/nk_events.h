#ifndef NK_EVENTS_H
#define NK_EVENTS_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdint.h>

/*
 * 各コンポーネント（計測・分析・カーテン・権限・電池・PCデバッグ）から
 * UI スレッドへ状態変化を伝える SDL カスタムイベント（ADR-0004 / CONTRIBUTING）。
 *
 * ワーカースレッドは LVGL を直接呼ばず、nk_events_push() のみを呼ぶ。
 */
typedef enum nk_event_kind {
    NK_EVENT_STATE_NONE = 0,
    NK_EVENT_CURTAIN_CHANGED,  /* カーテンの接続・操作状態が変化 */
    NK_EVENT_ANALYSIS_STATE,   /* 保存中・分析中・分析完了・分析失敗（Q11） */
    NK_EVENT_TRACKING_STATE,   /* 計測開始・経過・中断検出・再開・停止 */
    NK_EVENT_BATTERY_STATE,    /* 電池残量・充電状態の変化 */
    NK_EVENT_PERMISSION_STATE, /* マイク・通知・正確なアラーム・全画面通知の許可 */
    NK_EVENT_AUTOMODE_STATE,   /* 自動モードの有効・一時停止・再開 */
    NK_EVENT_DEBUG_OVERRIDE,   /* PC デバッグ状態切替・時刻早送り */
    NK_EVENT_KIND_COUNT
} nk_event_kind;

/* SDL カスタムイベント種別を登録する（複数回呼んでも安全）。SDL 未初期化時は 0 を返す */
uint32_t nk_events_init(void);

/* 登録済みの SDL イベント種別を返す（未登録時は 0） */
uint32_t nk_events_type(void);

/* 任意のスレッドから UI スレッドへ状態変化イベントを送信する */
bool nk_events_push(nk_event_kind kind, int32_t code, intptr_t data);

/* UI スレッドの SDL イベントループでカスタムイベントを取り出す */
bool nk_events_decode(const SDL_Event *ev, nk_event_kind *out_kind, int32_t *out_code,
                      intptr_t *out_data);

/* 送信回数カウンタ（単体テストおよび状態変化検知用） */
uint32_t nk_events_push_count(nk_event_kind kind);

/* 単体テスト向けリセット */
void nk_events_reset_for_test(void);

#endif /* NK_EVENTS_H */
