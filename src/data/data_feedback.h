#ifndef NK_DATA_FEEDBACK_H
#define NK_DATA_FEEDBACK_H

#include "data.h"

#define NK_DATA_FEEDBACK_RULES            13
#define NK_DATA_FEEDBACK_VALUES_CAPACITY  2048
#define NK_DATA_FEEDBACK_MESSAGE_CAPACITY 8192
#define NK_DATA_FEEDBACK_ACTION_CAPACITY  1024

typedef struct nk_data_feedback {
    int64_t session_id;
    char night_date[11];
    int rule;    /* 1〜13。DBではFB-01〜FB-13。 */
    int variant; /* FB-11は1〜3、その他は0。 */
    char algo_ver[32];
    int64_t generated_ms;
    char values_json[NK_DATA_FEEDBACK_VALUES_CAPACITY];
    char message_json[NK_DATA_FEEDBACK_MESSAGE_CAPACITY];
    char action_json[NK_DATA_FEEDBACK_ACTION_CAPACITY];
    int is_fallback;
} nk_data_feedback;

typedef struct nk_data_feedback_time {
    int has_value;
    int64_t value;
} nk_data_feedback_time;

typedef struct nk_data_feedback_state {
    nk_data_feedback_time shown;
    nk_data_feedback_time closed;
    nk_data_feedback_time applied;
} nk_data_feedback_state;

typedef enum nk_data_feedback_operation {
    NK_DATA_FEEDBACK_SHOWN = 0,
    NK_DATA_FEEDBACK_CLOSED,
    NK_DATA_FEEDBACK_APPLIED
} nk_data_feedback_operation;

/*
 * 終了済みセッションに生成結果を保存する。入力を呼び出し中だけ借用する。
 * JSONはオブジェクト。action_jsonの空文字だけはSQL NULLにする。
 * 同じ(session_id,rule)は更新し、表示・閉じる・適用の履歴は保持する。
 * generated_msはセッション終了以降、保存済みの生成時刻以降にする。
 * 未終了はNK_ERROR_ALREADY_RUNNING、不正な引数・ID・古い時刻はNK_ERROR_ARGUMENT。
 * JSON・SQL制約違反、DB失敗はNK_ERROR_DATABASE。
 * 全APIは接続を所有するスレッドから呼ぶ。呼び出し側のトランザクションを終了しない。
 */
nk_result nk_data_feedback_save(nk_data *data, const nk_data_feedback *record);

/*
 * 成功時だけ出力を更新する。該当なしはout_found=0で他の出力を保持する。
 * 見つかればout_found=1。出力の文字列はコピーであり、解放は不要。
 * 不正な保存内容・容量超過はNK_ERROR_FORMAT、DB失敗はNK_ERROR_DATABASE。
 */
nk_result nk_data_feedback_get(nk_data *data, int64_t session_id, int rule,
                               nk_data_feedback *out_record, nk_data_feedback_state *out_state,
                               int *out_found);

/*
 * UIで実際に表示・閉じる・適用が完了したときだけ呼ぶ。設定変更そのものは実行しない。
 * 同じ操作の最大時刻を保持する。閉じる・適用には先行する表示記録が必要。
 * 時刻は生成時刻・表示時刻以降。不正なID・順序・時刻はNK_ERROR_ARGUMENT。
 */
nk_result nk_data_feedback_mark(nk_data *data, int64_t session_id, int rule,
                                nk_data_feedback_operation operation, int64_t at_ms);

/*
 * 全保存記録から各ルールの最大操作時刻を取得する。配列の添字はrule-1。
 * 未操作はhas_value=0。成功時だけ配列全体を更新する。容量は必ず13要素。
 * 記録削除によって対応する履歴も消える。不正データはFORMAT、DB失敗はDATABASE。
 */
nk_result nk_data_feedback_history(nk_data *data,
                                   nk_data_feedback_state out_history[NK_DATA_FEEDBACK_RULES]);

/*
 * 最大5件をまとめて保存する。全件のsession_id・generated_msを引数と一致させる。
 * values_json.selectedを採用行はtrue、同じ計測の不採用行はfalseにする。
 * 不採用行も本文・操作履歴を保持する。空の配列は全件を不採用にする。
 * 既存行より古い時刻はARGUMENT。全更新が成功するか、全更新を戻す。
 * 呼び出し側のトランザクションを終了しない。入力は呼び出し中だけ借用する。
 */
nk_result nk_data_feedback_replace(nk_data *data, int64_t session_id, int64_t generated_ms,
                                   const nk_data_feedback *records, size_t count);

/*
 * UIが開いた生成結果に限って操作履歴を記録する。
 * expected_generated_msが一致し、selected=trueの行だけを原子的に更新する。
 * 古い生成結果・不採用の行・不正な操作時刻はARGUMENT。その他の条件はmarkと同じ。
 */
nk_result nk_data_feedback_mark_current(nk_data *data, int64_t session_id, int rule,
                                        int64_t expected_generated_ms,
                                        nk_data_feedback_operation operation, int64_t at_ms);

/* 今回の採用行で、今回生成後に非表示にされていないかを確認する。未登録は0。履歴は更新しない。 */
nk_result nk_data_feedback_can_show(nk_data *data, int64_t session_id, int rule,
                                    int64_t expected_generated_ms, int *out_can_show);

#endif
