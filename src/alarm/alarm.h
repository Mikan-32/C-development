#ifndef NK_ALARM_H
#define NK_ALARM_H

#include <stdbool.h>

/* アラームの状態。0を停止にし、ゼロ初期化したときに停止状態になるようにする。 */
typedef enum nk_alarm_state {
    NK_ALARM_STOPPED = 0,
    NK_ALARM_RINGING,
    NK_ALARM_SNOOZED
} nk_alarm_state;

/*
 * nk_alarm alarm = {0}; で初期化してから使う。
 * メンバーの更新は以下の関数に任せ、呼び出し側は読み取りに使う。
 * 音の再生や時刻の予約は行わず、状態と使用済みのスヌーズ回数だけを管理する。
 * 同じオブジェクトへの操作は、呼び出し側で直列に実行する。
 */
typedef struct nk_alarm {
    nk_alarm_state state;
    int used_count;
    int max_count;
} nk_alarm;

/* 使用回数が設定上限未満なら許可する。負の回数や0～5回以外の上限は許可しない。 */
bool nk_alarm_can_snooze(int used_count, int max_count);

/* 停止状態から鳴動を開始し、使用回数を0にする。不正な上限や動作中なら変更せずfalse。 */
bool nk_alarm_start(nk_alarm *alarm, int max_count);

/* 鳴動中で上限未満なら、使用回数を1増やしてスヌーズ待ちにする。拒否時は変更しない。 */
bool nk_alarm_snooze(nk_alarm *alarm);

/* 予約時刻になったときに呼ぶ。スヌーズ待ちから鳴動中に戻す。時刻の確認は呼び出し側。 */
bool nk_alarm_resume(nk_alarm *alarm);

/* 停止状態にする。使用回数は残す。停止済みでも成功し、NULLの場合だけfalse。 */
bool nk_alarm_stop(nk_alarm *alarm);

#endif
