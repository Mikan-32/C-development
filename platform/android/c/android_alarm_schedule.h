#ifndef NK_ANDROID_ALARM_SCHEDULE_H
#define NK_ANDROID_ALARM_SCHEDULE_H

#include "alarm_next.h"
#include "result.h"

/* 他の種類の予約と重複させない、ユーザー設定のアラーム用ID。 */
#define NK_ANDROID_USER_ALARM_ID 80001

/*
 * SDLのJNI環境を使えるUIスレッドから呼ぶ。
 * 設定は保存済みの値を渡す。設定の保存・変更は行わない。
 * 両方オフなら取り消し、オンなら次の日時を選んで1件予約する。
 * 成功時だけout_nextを書き換える。失敗時の以前の予約はKotlin側で復元を試みる。
 */

/* 端末の日時を読み、Cで次回を選び、Androidへ予約または取り消しを渡す。 */
nk_result nk_android_alarm_apply(const nk_alarm_settings *settings, nk_alarm_next *out_next);

#endif
