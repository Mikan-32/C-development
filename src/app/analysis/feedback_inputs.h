#ifndef NK_APP_FEEDBACK_INPUTS_H
#define NK_APP_FEEDBACK_INPUTS_H

#include "data_night_history.h"
#include "observations.h"

#define NK_APP_SOUND_NAME_CAPACITY 128

typedef struct nk_app_feedback_source {
    int64_t session_id;
    int noise_events_complete;
    int sound_events_complete;
    int alarm_events_complete;
} nk_app_feedback_source;

typedef struct nk_app_sound_label {
    int sound_id;
    const char *name;
} nk_app_sound_label;

typedef struct nk_app_feedback_options {
    const nk_app_feedback_source *sources;
    size_t source_count;
    const nk_app_sound_label *sounds;
    size_t sound_count;
} nk_app_feedback_options;

typedef struct nk_app_feedback_inputs {
    int recorded_nights;
    size_t night_count;
    nk_feedback_night nights[NK_FB_NIGHT_CAPACITY];
    nk_feedback_night_detail details[NK_FB_NIGHT_CAPACITY];
    nk_optional_int sound_ids[NK_FB_NIGHT_CAPACITY];
    char sound_names[NK_FB_NIGHT_CAPACITY][NK_APP_SOUND_NAME_CAPACITY];
} nk_app_feedback_inputs;

/*
 * 読み込み済みの履歴を、ルール判定と文面生成に使う入力へ変換する。
 * 現在の分析版を対象に再計算し、保存済みの品質・段階・指標との一致を確認する。
 * options=NULLは取得機能の状態・音源名ともに不明。イベント0件から完全性を推測しない。
 * sourcesの各フラグは、その計測時に取得機能が動き、全保存分を読めたと確認できる場合だけ1。
 * source_countは最大14。同一session_idの設定、同一sound_idの名前は重複不可。
 * 音源名は実際の音源表を渡す。NUL終端の空でない文字列で、容量は末尾NULを含め128バイト。
 * 実際に観測されたsound_idと一致する名前だけをコピーする。不明な名前はNULLのまま。
 * 入力は呼び出し中だけ借用する。*out_inputsは事前にNULLにする。
 * 成功時だけ所有権を返す。出力を読み取り専用として扱い、free関数で一括解放する。
 * 出力は入力履歴・音源表の解放後も利用可能。DB・表示履歴・設定は変更しない。
 * 不正引数・設定はARGUMENT、不整合な保存内容・版違いはFORMAT、確保失敗はMEMORY。
 * エラー時は出力を変更しない。
 */
nk_result nk_app_build_feedback_inputs(const nk_data_night_history *history,
                                       const nk_app_feedback_options *options,
                                       nk_app_feedback_inputs **out_inputs);

/* buildで得た出力を解放する。NULLは何もしない。 */
void nk_app_feedback_inputs_free(nk_app_feedback_inputs *inputs);

#endif
