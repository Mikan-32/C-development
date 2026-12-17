#ifndef NK_ANDROID_ALARM_RUNTIME_H
#define NK_ANDROID_ALARM_RUNTIME_H

#include "alarm.h"
#include "alarm_settings.h"
#include "result.h"

typedef struct nk_android_alarm_snapshot {
    nk_alarm alarm;
    int alarm_id;
    bool stop_failed;
} nk_android_alarm_snapshot;

// メインスレッドから設定をコピーする。鳴動中の設定は途中で変更しない。
void nk_android_alarm_runtime_configure(const nk_alarm_settings *settings);

// 受信済み通知と期限を処理する。JNIからも呼べる。LVGLは操作しない。
nk_result nk_android_alarm_runtime_process(void);

// 指定したIDの停止操作を登録して処理する。実行結果はsnapshotで確認する。
nk_result nk_android_alarm_runtime_stop(int alarm_id);

// 鳴動中の状態をコピーする。鳴動がなければ停止状態を返す。
void nk_android_alarm_runtime_snapshot(nk_android_alarm_snapshot *out_snapshot);

#endif
