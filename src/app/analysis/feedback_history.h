#ifndef NK_APP_FEEDBACK_HISTORY_H
#define NK_APP_FEEDBACK_HISTORY_H

#include "data.h"
#include "selection.h"

typedef struct nk_app_feedback_history {
    nk_feedback_selection_context selection;
    int day_offset;
} nk_app_feedback_history;

/*
 * DBの規則別操作履歴を、評価日からの暦日差へ変換する。
 * now_msはUTCミリ秒。tz_minは評価時点のUTCとの差（-840〜840分）。
 * anchor_dateは履歴読み込みの基準日（YYYY-MM-DD）。day_offsetを各夜のdays_agoに足す。
 * 未来の操作時刻は今日（0日前）として待機させる。極端に古い履歴の日数はINT_MAXに抑える。
 * evidence_changedは確認済みの変化だけ1。NULLなら全て0。添字0は未使用で0にする。
 * 入力を呼び出し中だけ借用する。成功時だけ出力を更新する。解放は不要。
 * 接続を所有するスレッドから呼ぶ。DB・トランザクションは変更しない。
 * 不正引数・設定はARGUMENT、不正な保存履歴はFORMAT、DB失敗はDATABASE。
 */
nk_result nk_app_load_feedback_history(nk_data *data, int64_t now_ms, int tz_min,
                                       const char *anchor_date, int recorded_nights,
                                       const int *evidence_changed,
                                       nk_app_feedback_history *out_history);

#endif
