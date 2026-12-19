#ifndef NK_ANDROID_ALARM_RUNTIME_H
#define NK_ANDROID_ALARM_RUNTIME_H

#include "alarm.h"
#include "alarm_control.h"
#include "alarm_settings.h"
#include "result.h"

#include <stdint.h>

// 通常の予約を上書きしないよう、スヌーズ専用の予約IDを使う。
#define NK_ANDROID_USER_SNOOZE_ID 80002
#define NK_ANDROID_AUTO_SNOOZE_ID 80003

typedef struct nk_android_alarm_snapshot {
    nk_alarm alarm;
    int alarm_id;
    bool stop_failed;
    bool snooze_failed;
    bool can_snooze;
    bool busy;
    int snooze_min;
    int64_t next_utc_ms;
} nk_android_alarm_snapshot;

// メインスレッドから設定をコピーする。鳴動中の設定は途中で変更しない。
void nk_android_alarm_runtime_configure(const nk_alarm_settings *settings);

// 受信済み通知と期限を処理する。JNIからも呼べる。LVGLは操作しない。
nk_result nk_android_alarm_runtime_process(void);

// 指定したIDの停止操作を登録して処理する。実行結果はsnapshotで確認する。
nk_result nk_android_alarm_runtime_stop(int alarm_id);

// 鳴動中を優先し、次にスヌーズ待ちの状態をコピーする。
void nk_android_alarm_runtime_snapshot(nk_android_alarm_snapshot *out_snapshot);

// スヌーズを登録して処理する。実行結果はsnapshotで確認する。
nk_result nk_android_alarm_runtime_snooze(int alarm_id);

// 手動・自動モードと、それぞれのスヌーズ用の予約IDかを確認する。
bool nk_android_alarm_runtime_accepts_id(int alarm_id);

// 通常ID・スヌーズIDのどちらからでも、通常IDを持つ保存値を書き出す。
nk_result nk_android_alarm_runtime_export(int alarm_id, nk_alarm_checkpoint *out_checkpoint);

// 既存の予約・通知に対応する保存値を、未初期化の制御へ一度だけ復元する。
// 新しい通常アラームの到来では呼ばない。復元後はprocessで期限を確認する。
nk_result nk_android_alarm_runtime_restore(int notification_id,
                                           const nk_alarm_checkpoint *checkpoint);

#if defined(NK_ANDROID_ALARM_RUNTIME_TEST)
// 単体テスト専用。実際の起動・画面復帰では呼ばない。
void nk_android_alarm_runtime_reset_for_test(void);
#endif

// 通知からの起動を処理する。通常通知は既存の鳴動記録がある場合だけ復元する。
nk_result nk_android_alarm_runtime_on_launch(int reason, int notification_id);

#endif
