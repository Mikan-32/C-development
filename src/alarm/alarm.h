#ifndef NK_ALARM_H
#define NK_ALARM_H

#include <stdbool.h>

/* 使用回数が設定上限未満なら許可する。負の回数や0～5回以外の上限は許可しない。 */
bool nk_alarm_can_snooze(int used_count, int max_count);

#endif
