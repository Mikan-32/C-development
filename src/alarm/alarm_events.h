#ifndef NK_ALARM_EVENTS_H
#define NK_ALARM_EVENTS_H

#include <stdbool.h>
#include <stdint.h>

#define NK_ALARM_EVENT_CAPACITY 32U

// Androidの操作番号とは別に、C内部で使う通知の種類を定義する。
typedef enum nk_alarm_event_kind {
    NK_ALARM_EVENT_RING = 1,
    NK_ALARM_EVENT_STOP,
    NK_ALARM_EVENT_SNOOZE
} nk_alarm_event_kind;

// スレッド間で受け渡す通知。経過時間は同じ基準のミリ秒で渡す。
typedef struct nk_alarm_event {
    nk_alarm_event_kind kind;
    int alarm_id;
    int64_t elapsed_ms;
} nk_alarm_event;

/*
 * SDLやUIの初期化前から使える、プロセス内の受信箱。
 * 通知は値としてコピーし、登録された順番に取り出す。
 * OSへの予約・アラームの状態判断・LVGLの操作は行わない。
 * プロセス終了後の復元用の保存領域ではない。
 */

// 通知を登録する。不正な値や満杯の場合は変更せずfalseを返す。
bool nk_alarm_events_post(const nk_alarm_event *event);

// 最も古い通知を1件取り出す。空やNULLの場合は出力を変更せずfalseを返す。
bool nk_alarm_events_take(nk_alarm_event *out_event);

// テスト用に受信箱を空にする。実際のUI起動・画面復帰では呼ばない。
void nk_alarm_events_reset_for_test(void);

#endif
