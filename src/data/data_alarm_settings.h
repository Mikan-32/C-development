#ifndef NK_DATA_ALARM_SETTINGS_H
#define NK_DATA_ALARM_SETTINGS_H

#include "alarm_settings.h"
#include "data.h"

/*
 * DB接続を所有するスレッドから呼ぶ。設定の保存に計測同意は不要。
 * loadは保存済み設定がなければ初期値を返す。失敗時は出力を変更しない。
 * saveは単一のSQL文で全項目を保存する。呼び出し元のトランザクション中は拒否する。
 */

/* 暗号化DBから設定を読み込み、形式と範囲を確認して返す。 */
nk_result nk_data_alarm_settings_load(nk_data *data, nk_alarm_settings *out_settings);

/* 設定全体を保存し、DBへの反映が成功した場合だけNK_OKを返す。 */
nk_result nk_data_alarm_settings_save(nk_data *data, const nk_alarm_settings *settings);

#endif
