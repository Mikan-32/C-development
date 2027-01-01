#include "alarm.h"

#include <stddef.h>

/* 停止中かつ上限が0～5回なら、新しい鳴動を開始して使用回数を初期化する。 */
bool nk_alarm_start(nk_alarm *alarm, int max_count) {
    if (alarm == NULL || alarm->state != NK_ALARM_STOPPED || max_count < 0 || max_count > 5)
        return false;

    alarm->state = NK_ALARM_RINGING;
    alarm->used_count = 0;
    alarm->max_count = max_count;
    return true;
}

/* 鳴動中で次のスヌーズが可能なら、使用回数を1増やして待機状態にする。 */
bool nk_alarm_snooze(nk_alarm *alarm) {
    if (alarm == NULL || alarm->state != NK_ALARM_RINGING)
        return false;
    if (!nk_alarm_can_snooze(alarm->used_count, alarm->max_count))
        return false;

    ++alarm->used_count;
    alarm->state = NK_ALARM_SNOOZED;
    return true;
}

/* スヌーズ待ちから再鳴動する。上限まで使用済みでも、最後の再鳴動は許可する。 */
bool nk_alarm_resume(nk_alarm *alarm) {
    if (alarm == NULL || alarm->state != NK_ALARM_SNOOZED)
        return false;

    alarm->state = NK_ALARM_RINGING;
    return true;
}

/* 停止状態にする。使用回数は次に開始するまで保持する。 */
bool nk_alarm_stop(nk_alarm *alarm) {
    if (alarm == NULL)
        return false;

    alarm->state = NK_ALARM_STOPPED;
    return true;
}
