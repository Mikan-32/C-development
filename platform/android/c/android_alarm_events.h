#ifndef NK_ANDROID_ALARM_EVENTS_H
#define NK_ANDROID_ALARM_EVENTS_H

#include "alarm_events.h"

// Androidの予約種別を確認し、アラームの到来だけをCの受信箱へ登録する。
bool nk_android_alarm_events_on_scheduled(int id, int kind, int64_t elapsed_ms);

// Androidの操作番号をCの通知へ変換する。対象外・不正値・満杯はfalseを返す。
bool nk_android_alarm_events_on_action(int action, int id, int64_t elapsed_ms);

#endif
