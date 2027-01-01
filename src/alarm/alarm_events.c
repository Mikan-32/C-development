#include "alarm_events.h"

#include <stdatomic.h>
#include <stddef.h>

// 配列と読み取り位置を、複数のスレッドが同時に変更しないための印。
static atomic_flag s_lock = ATOMIC_FLAG_INIT;
static nk_alarm_event s_events[NK_ALARM_EVENT_CAPACITY];
static unsigned int s_head;
static unsigned int s_count;

// 他のスレッドが、短い共有領域の更新を終えるまで待つ。
static void lock_events(void) {
    while (atomic_flag_test_and_set_explicit(&s_lock, memory_order_acquire)) {
        // 更新中はコピーと添字の変更だけを行い、OSやUIの関数は呼ばない。
    }
}

// 共有領域の使用を終え、次のスレッドが更新できるようにする。
static void unlock_events(void) {
    atomic_flag_clear_explicit(&s_lock, memory_order_release);
}

// 種類・予約ID・経過時間を確認してから、通知を値として保存する。
bool nk_alarm_events_post(const nk_alarm_event *event) {
    if (event == NULL || event->kind < NK_ALARM_EVENT_RING || event->kind > NK_ALARM_EVENT_SNOOZE ||
        event->alarm_id < 1 || event->alarm_id > 99999 || event->elapsed_ms < 0)
        return false;

    lock_events();

    if (s_count == NK_ALARM_EVENT_CAPACITY) {
        unlock_events();
        return false;
    }

    unsigned int tail = (s_head + s_count) % NK_ALARM_EVENT_CAPACITY;

    s_events[tail] = *event;
    s_count++;

    unlock_events();
    return true;
}

// 先頭の通知をコピーして取り出し、残りの通知の順序を保つ。
bool nk_alarm_events_take(nk_alarm_event *out_event) {
    if (out_event == NULL)
        return false;

    lock_events();

    if (s_count == 0) {
        unlock_events();
        return false;
    }

    *out_event = s_events[s_head];
    s_head = (s_head + 1U) % NK_ALARM_EVENT_CAPACITY;
    s_count--;

    unlock_events();
    return true;
}

// 次のテストへ通知を持ち越さないよう、読み取り位置と件数を初期化する。
void nk_alarm_events_reset_for_test(void) {
    lock_events();
    s_head = 0;
    s_count = 0;
    unlock_events();
}
