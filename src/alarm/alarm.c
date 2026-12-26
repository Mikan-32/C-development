#include "alarm.h"

/* 入力の範囲と使用回数を確認し、次のスヌーズを許可するか返す。 */
bool nk_alarm_can_snooze(int used_count, int max_count) {
    return used_count >= 0 && max_count >= 0 && max_count <= 5 && used_count < max_count;
}
