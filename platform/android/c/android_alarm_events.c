#include "android_alarm_events.h"

// NativeBridge.SCHED_ALARMの0だけを、C内部の鳴動通知へ変換する。
bool nk_android_alarm_events_on_scheduled(int id, int kind, int64_t elapsed_ms) {
    if (kind != 0)
        return false;

    nk_alarm_event event = {.kind = NK_ALARM_EVENT_RING, .alarm_id = id, .elapsed_ms = elapsed_ms};

    return nk_alarm_events_post(&event);
}

// スヌーズ0・停止1を変換し、計測停止や自動モード操作は混ぜない。
bool nk_android_alarm_events_on_action(int action, int id, int64_t elapsed_ms) {
    nk_alarm_event_kind kind;

    if (action == 0)
        kind = NK_ALARM_EVENT_SNOOZE;
    else if (action == 1)
        kind = NK_ALARM_EVENT_STOP;
    else
        return false;

    nk_alarm_event event = {.kind = kind, .alarm_id = id, .elapsed_ms = elapsed_ms};

    return nk_alarm_events_post(&event);
}
