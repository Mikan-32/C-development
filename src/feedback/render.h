#ifndef NK_FEEDBACK_RENDER_H
#define NK_FEEDBACK_RENDER_H

#include "selection.h"

#define NK_FB_TEXT_CAPACITY 384
#define NK_FB_BODY_CAPACITY 1024
#define NK_FB_VALUE_LIMIT   32

typedef struct nk_feedback_text_value {
    const char *name;
    const char *value;
} nk_feedback_text_value;

typedef struct nk_feedback_evidence {
    char name[96];
    char value[192];
} nk_feedback_evidence;

typedef struct nk_feedback_message {
    nk_feedback_rule rule;
    nk_feedback_variant variant;
    int priority;
    char rule_id[6];
    char title[NK_FB_TEXT_CAPACITY];
    char body[NK_FB_BODY_CAPACITY];
    nk_feedback_evidence evidence[3];
    size_t evidence_count;
    char steps[3][NK_FB_TEXT_CAPACITY];
    size_t step_count;
} nk_feedback_message;

/*
 * 分を表示用に整形する。clockは0時からの分で、負数・翌日分も正規化する。
 * 小数は最も近い整数分へ丸める（0.5分は切り上げ）。
 * clockは「0:12」、durationは「1時間10分」「1時間」「10分」の形。
 * durationは0〜INT_MAX分。out_textは呼び出し側が用意し、capacityはバイト数。
 * 不正な引数はNK_ERROR_ARGUMENT、容量不足はNK_ERROR_FORMAT。
 * エラー時はout_textを変更しない。
 */
nk_result nk_feedback_format_clock(double minutes, char *out_text, size_t capacity);
nk_result nk_feedback_format_duration(double minutes, char *out_text, size_t capacity);

/*
 * 選択した文型の{名前}をvaluesで置き換え、出力にコピーする。
 * nameは英小文字・数字・_。名前は重複させず、最大NK_FB_VALUE_LIMIT件。
 * name/valueは空でないUTF-8のNUL終端文字列。値の中の{...}や%sは解釈しない。
 * 必要な値がない場合はNK_ERROR_FORMAT。未取得を0で補わない。
 * is_fallback=1はFB-09だけで使い、接続を勧める2つ目の手順を省く。
 * 入力は呼び出し中だけ借用し、保持しない。出力は呼び出し側が所有する。
 * 出力に動的確保した領域はなく、解放は不要。設定変更は行わない。
 * 不正な引数はNK_ERROR_ARGUMENT、容量不足・差し込み不足はNK_ERROR_FORMAT。
 * エラー時はout_messageを変更しない。長い文を途中で切り捨てない。
 */
nk_result nk_feedback_render(const nk_feedback_choice *choice, const nk_feedback_text_value *values,
                             size_t value_count, nk_feedback_message *out_message);

#endif
