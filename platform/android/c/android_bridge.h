#ifndef NK_ANDROID_BRIDGE_H
#define NK_ANDROID_BRIDGE_H
#include "alarm_control.h"
#include "alarm_settings.h"
#include "result.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NK_ANDROID_DB_KEY_SIZE 32

// 夜間サービスで、マイク使用と音声再生を指定するフラグ。
typedef enum nk_android_night_flag {
    NK_ANDROID_NIGHT_MIC = 1,
    NK_ANDROID_NIGHT_PLAYBACK = 2
} nk_android_night_flag;

// Kotlinから通知されるサービス状態の数値に合わせる。
typedef enum nk_android_night_state {
    NK_ANDROID_NIGHT_STARTED = 0,
    NK_ANDROID_NIGHT_STOPPED = 1,
    NK_ANDROID_NIGHT_FAILED = 2
} nk_android_night_state;

void nk_android_bridge_clear_key(void *key, size_t key_size);
nk_result nk_android_bridge_db_key(unsigned char *out_key, size_t key_size);
nk_result nk_android_bridge_night_start(unsigned int flags, const char *title, const char *body);
nk_result nk_android_bridge_night_stop(void);
nk_result nk_android_bridge_night_stop_now(void);
nk_android_night_state nk_android_bridge_night_state(void);
nk_result nk_android_bridge_notifications_allowed(int *out_allowed);

// 現在のUTC時刻と、各曜日のアラーム候補時刻をまとめる。
typedef struct nk_android_alarm_clock {
    int64_t utc_now_ms;
    int weekday;
    int64_t weekday_ms[7];
    int64_t weekend_ms[7];
} nk_android_alarm_clock;

// 同じ日時・タイムゾーンの候補をCで作る。成功時だけ出力を書き換える。
nk_result nk_android_bridge_alarm_clock(const nk_alarm_settings *settings,
                                        nk_android_alarm_clock *out_clock);

// アラームに関係するAndroidの許可状態。
typedef struct nk_android_alarm_permissions {
    bool exact_alarm;
    bool full_screen;
    bool notifications;
} nk_android_alarm_permissions;

// アラーム関連の許可を確認する。成功した場合だけ出力を書き換える。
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

// 未発火の予約を取り消す。既に鳴っている通知の停止とは別の操作。
nk_result nk_android_bridge_alarm_cancel(int id);

// 指定したAndroid機能の許可状態を確認する。
nk_result nk_android_bridge_capability(int cap, int *out_allowed);

// 指定したAndroidの設定画面を開く。
nk_result nk_android_bridge_open_settings(int page);

// 指定した種類とIDで通知を表示する。
nk_result nk_android_bridge_post_notice(int kind, int id, const char *title, const char *body);

// 自動モードなどから使う共通の予約登録を、JNI経由で依頼する。
nk_result nk_android_bridge_schedule(int schedule_id, int64_t at_ms, int kind, int flags,
                                     int timeout_ms, const char *title, const char *body);

// カーテンを開閉する予約を登録する。
nk_result nk_android_bridge_schedule_curtain(int schedule_id, int64_t at_ms, int kind,
                                             int timeout_ms, const char *title, const char *body);

// カーテンの予約を取り消す。
nk_result nk_android_bridge_cancel_curtain(int schedule_id);

// 自動モードからAndroid機能を使うための接続処理を初期化する。
void nk_android_bridge_init_automode(void);

// スリープ時間を含む経過ミリ秒を取得する。成功時だけ出力を書き換える。
nk_result nk_android_bridge_alarm_elapsed_ms(int64_t *out_ms);

// 既存のKotlin関数へ鳴動停止を依頼する。NK_OKはJNI呼び出しの完了を表す。
nk_result nk_android_bridge_alarm_ringing_stop(int id);

// 現在のUTCミリ秒を取得する。成功時だけ出力を書き換える。
nk_result nk_android_bridge_alarm_utc_ms(int64_t *out_ms);

// 保存先の読み書きが、両方とも接続されているかを返す。
bool nk_android_bridge_alarm_checkpoint_supported(void);

// 通常IDをキーに保存値を読む。未接続・記録なしはNOT_RUNNING、破損はIO。
// 失敗した場合はout_checkpointを変更しない。
nk_result nk_android_bridge_alarm_checkpoint_read(int alarm_id,
                                                  nk_alarm_checkpoint *out_checkpoint);

// 保存の完了を待つ。成功を受け取ってからスヌーズ予約を行う。
nk_result nk_android_bridge_alarm_checkpoint_write(const nk_alarm_checkpoint *checkpoint);

#endif
