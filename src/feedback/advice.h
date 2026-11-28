#ifndef NK_FEEDBACK_ADVICE_H
#define NK_FEEDBACK_ADVICE_H

#include "render.h"

typedef enum nk_feedback_action_type {
    NK_FB_ACTION_NONE = 0,
    NK_FB_ACTION_SET_REMINDER,
    NK_FB_ACTION_SET_CURTAIN_OPEN,
    NK_FB_ACTION_SET_CURTAIN_LEAD,
    NK_FB_ACTION_OPEN_SOUND,
    NK_FB_ACTION_OPEN_PLACEMENT_CHECK,
    NK_FB_ACTION_OPEN_CURTAIN_SETUP
} nk_feedback_action_type;

typedef struct nk_feedback_action {
    nk_feedback_action_type type;
    int value;
    int requires_confirmation;
} nk_feedback_action;

typedef struct nk_feedback_night_detail {
    int days_ago;
    nk_optional_double bed_clock_min;
    nk_optional_double wake_clock_min;
    nk_optional_double light_clock_min;
    const char *sound_name;
} nk_feedback_night_detail;

typedef struct nk_feedback_advice_context {
    nk_feedback_night_detail nights[NK_FB_NIGHT_CAPACITY];
    nk_optional_double alarm_clock_min;
    nk_optional_int automode_on;
} nk_feedback_advice_context;

typedef struct nk_feedback_advice {
    nk_feedback_message message;
    nk_feedback_action action;
} nk_feedback_advice;

/*
 * 判定と同じ入力から根拠を集計し、選択した1件の文章・提案を作る。
 * 品質OKかつ0〜6日前の値だけを使い、スコア比較の前期間は7〜13日前。
 * FB-03のnは目標未達の全夜数、shortはその夜の不足分の平均、avg_tstは有効値全体の平均。
 * context.nights[i]はinput.nights[i]と同じ記録。値がある場合はdays_agoも一致させる。
 * bed_clock_minはセッション開始時刻。FB-03はその中央値を15分早めて提案する。
 * FB-01の通知の提案時刻は、文型の寝る時刻の提案と同じ中央値にする。
 * FB-05のsound_nameは、名前が分かる直近のサウンドあり・寝つき値ありの夜から選ぶ。
 * FB-07は該当する各夜の覚醒・光の時刻と、現在のalarm_clock_minが必要。
 * 光の時刻は覚醒の前20分以内。時刻は0時からの分で、翌日分も指定できる。
 * contextがNULLなら補助記録・設定は不明として扱う。
 * 必要な根拠がなければNK_ERROR_FORMAT。数値・時刻・音源名を作り足さない。
 * action.valueは時刻なら0〜1439分、SET_CURTAIN_LEADなら前倒しの分数。
 * 設定変更のactionにはrequires_confirmation=1を付け、ここでは実行しない。
 * 入力は呼び出し中だけ借用する。出力は呼び出し側が所有し、解放は不要。
 * 不正な引数・設定はNK_ERROR_ARGUMENT、不整合な記録・容量不足はNK_ERROR_FORMAT。
 * エラー時はout_adviceを変更しない。表示履歴も更新しない。
 */
nk_result nk_feedback_build_advice(const nk_feedback_rule_input *input,
                                   const nk_feedback_choice *choice,
                                   const nk_feedback_advice_context *context,
                                   nk_feedback_advice *out_advice);

#endif
