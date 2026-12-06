#ifndef NK_ANDROID_BRIDGE_H
#define NK_ANDROID_BRIDGE_H
#include "alarm_settings.h"
#include "result.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define NK_ANDROID_DB_KEY_SIZE 32
typedef enum nk_android_night_flag {
    NK_ANDROID_NIGHT_MIC = 1,
    NK_ANDROID_NIGHT_PLAYBACK = 2
} nk_android_night_flag;
nk_result nk_android_bridge_db_key(unsigned char *out_key, size_t key_size);
void nk_android_bridge_clear_key(void *key, size_t key_size);
nk_result nk_android_bridge_night_start(unsigned int flags, const char *title, const char *body);
nk_result nk_android_bridge_night_stop(void);

nk_result nk_android_bridge_night_stop_now(void);
typedef enum nk_android_night_state {
    NK_ANDROID_NIGHT_STARTED = 0,
    NK_ANDROID_NIGHT_STOPPED = 1,
    NK_ANDROID_NIGHT_FAILED = 2
} nk_android_night_state;
nk_android_night_state nk_android_bridge_night_state(void);
nk_result nk_android_bridge_notifications_allowed(int *out_allowed);

typedef struct nk_android_alarm_clock {
    int64_t utc_now_ms;
    int weekday;
    int64_t weekday_ms[7];
    int64_t weekend_ms[7];
} nk_android_alarm_clock;

/* 同じ日時・タイムゾーンの候補を受け取る。未接続はNK_ERROR_NOT_RUNNING。 */
nk_result nk_android_bridge_alarm_clock(const nk_alarm_settings *settings,
                                        nk_android_alarm_clock *out_clock);

typedef struct nk_android_alarm_permissions {
    bool exact_alarm;
    bool full_screen;
    bool notifications;
} nk_android_alarm_permissions;

/* アラーム関連の許可を確認する。成功時だけ出力を書き換える。 */
nk_result nk_android_bridge_alarm_permissions(nk_android_alarm_permissions *out_permissions);

/*
 * idは1～99999で、他の種類の予約と重複させない。
 * at_utc_msは1970年からのUTCミリ秒。title/bodyは絵文字を含まないBMPのUTF-8。
 * スヌーズ可否はCで決める。全画面表示の許可がなくても予約はできる。
 * 正確なアラーム・通知が許可されていなければNK_ERROR_PERMISSION_REQUIREDを返す。
 * SDLのJNI環境を取得できるスレッドから呼ぶ。
 */
nk_result nk_android_bridge_alarm_schedule(int id, int64_t at_utc_ms, bool snooze_allowed,
                                           const char *title, const char *body);

/* 未発火の予約を取り消す。すでに鳴っている通知の停止は別の操作。 */
nk_result nk_android_bridge_alarm_cancel(int id);
#endif
