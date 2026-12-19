#ifndef NK_ALARM_CONTROL_H
#define NK_ALARM_CONTROL_H

#include "alarm_timer.h"

#include <stddef.h>

#define NK_ALARM_STOP_RETRY_MS INT64_C(1000)

// 実際の停止・再予約を、呼び出し側から受け取る。
typedef struct nk_alarm_control_ops {
    // cancel_snoozeがtrueなら、保留中のスヌーズ予約も取り消す。
    bool (*stop)(int id, bool cancel_snooze, void *userdata);

    // 次回を予約し、現在の鳴動を止める。必要な処理が完了したらtrue。
    bool (*snooze)(int id, int64_t at_utc_ms, bool snooze_allowed, void *userdata);
} nk_alarm_control_ops;

// メンバーは読み取り専用とし、変更は以下の関数へ任せる。
typedef struct nk_alarm_control {
    nk_alarm_timer timer;
    int alarm_id;
    nk_alarm_control_ops ops;
    void *userdata;
    bool stop_failed;
    bool snooze_failed;
    int64_t last_checked_ms;
    int64_t retry_at_ms;
} nk_alarm_control;

/*
 * nk_alarm_control control = {0}; で初期化する。
 * 同じオブジェクトへの操作は直列に呼び、コールバックから再操作しない。
 * now_msは、同じ基準で増加する経過ミリ秒を使う。
 * userdataは、アラームが動作している間は有効にしておく。
 *
 * opsのtrueは必要な停止・再予約処理が完了したことを表す。
 * falseの場合、Cのタイマーと使用回数は確定しない。
 * OS側に途中の変更が残る場合、その回復・再同期はopsの実装側で行う。
 */

// 到来したアラームの制御を開始する。音を鳴らす処理自体は行わない。
bool nk_alarm_control_start(nk_alarm_control *control, int id, int max_count, int snooze_min,
                            int64_t now_ms, const nk_alarm_control_ops *ops, void *userdata);

// 現在の状態・時刻・接続先から、スヌーズを実行できるか確認する。
bool nk_alarm_control_can_snooze(const nk_alarm_control *control, int64_t now_ms);

// 停止を依頼し、成功した場合だけ停止状態にする。停止済みも成功。
bool nk_alarm_control_stop(nk_alarm_control *control);

// 次回を予約し、成功した場合だけ回数と期限を更新する。
bool nk_alarm_control_snooze(nk_alarm_control *control, int64_t utc_now_ms, int64_t now_ms);

// 期限を確認する。返り値は処理の成否、状態変化はout_changedで返す。
// 自動停止の失敗後でも、手動のstopは待たずに呼び出せる。
bool nk_alarm_control_update(nk_alarm_control *control, int64_t now_ms, bool *out_changed);

#define NK_ALARM_CHECKPOINT_VERSION 1

// 保存先へ渡す値だけを保持し、ポインタや経過時間の基準は保存しない。
typedef struct nk_alarm_checkpoint {
    int version;
    int alarm_id;
    nk_alarm_state state;
    int used_count;
    int max_count;
    int snooze_min;
    int64_t deadline_utc_ms;
    int64_t saved_utc_ms;
} nk_alarm_checkpoint;

#define NK_ALARM_CHECKPOINT_FIELDS 8

// 保存用の8項目へ変換する。個数や内容が不正なら出力は変更しない。
bool nk_alarm_checkpoint_encode(const nk_alarm_checkpoint *checkpoint, int64_t *out_values,
                                size_t value_count);

// 保存済みの8項目を検証して読み戻す。整数の範囲外や不正な状態は拒否する。
bool nk_alarm_checkpoint_decode(const int64_t *values, size_t value_count,
                                nk_alarm_checkpoint *out_checkpoint);

/*
 * 保存先では各項目を個別に読み書きする。構造体のメモリー全体は保存しない。
 * UTCと経過時間は、同じ時点で取得した値を渡す。
 * 復元先は停止中のオブジェクトとし、opsとuserdataを改めて接続する。
 * 現在のUTCが保存時刻より前なら復元しない。
 * 復元直後にupdateを呼び、期限切れの停止を処理する。
 * 両関数とも、失敗した場合は出力先を変更しない。
 */

// 使用回数・設定・UTCの期限を、保存用の値へ書き出す。
bool nk_alarm_control_export(const nk_alarm_control *control, int64_t utc_now_ms,
                             int64_t elapsed_now_ms, nk_alarm_checkpoint *out_checkpoint);

// 保存値を検証し、新しい経過時間の基準で状態と期限を復元する。
bool nk_alarm_control_restore(nk_alarm_control *control, const nk_alarm_checkpoint *checkpoint,
                              int64_t utc_now_ms, int64_t elapsed_now_ms,
                              const nk_alarm_control_ops *ops, void *userdata);

#endif
