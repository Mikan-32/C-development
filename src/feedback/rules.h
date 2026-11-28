#ifndef NK_FEEDBACK_RULES_H
#define NK_FEEDBACK_RULES_H

#include "quality.h"
#include "templates.h"

#define NK_FB_NIGHT_CAPACITY 14

typedef struct nk_feedback_night {
    int days_ago;
    nk_analysis_quality quality;
    unsigned int reasons;
    nk_optional_double onset_clock_min;
    nk_optional_double tst_min;
    nk_optional_double sol_min;
    nk_optional_double snore_min;
    nk_optional_int score;
    nk_optional_int weekend;
    nk_optional_int sound;
    nk_optional_int snoozes;
    nk_optional_int noise_awakenings;
    nk_optional_double wake_early_min;
    nk_optional_double light_rise_lx;
} nk_feedback_night;

typedef struct nk_feedback_rule_input {
    const nk_feedback_night *nights;
    size_t night_count;
    int target_sleep_min;
    nk_optional_int curtain_connected;
    nk_optional_int curtain_before_alarm;
} nk_feedback_rule_input;

typedef struct nk_feedback_rule_result {
    int matched[NK_FB_RULE_COUNT + 1];
    nk_feedback_variant fb11_variant;
    int ok_nights7;
    int ok_nights14;
} nk_feedback_rule_result;

/*
 * AI-5の13規則を評価し、matched[NK_FB_RULE_01]などで候補を返す。
 * nightsは最新から最大14夜、同じ日付は1件。days_agoは評価日からの日数。
 * 0〜6日前が直近7日、0〜13日前が直近14日。欠測日のダミー行は不要。
 * FB-13だけは日数によらず、配列の先頭から5夜を調べる。
 * optionalのhas_value=0は不明。未取得を0や「なし」に置き換えない。
 * onset_clock_minは0時からの分。日付をまたぐ値も正規化する。
 * snore_minは表示条件を満たした集計値。sound/weekendは既知のときだけ設定する。
 * noise_awakeningsはNOISEのあと0〜2分以内に始まった中途覚醒の回数。
 * 同じ中途覚醒を複数回数えない。不明な場合はhas_value=0にする。
 * wake_early_minは予定の起床時刻から実際の最終覚醒を引いた分数。
 * light_rise_lxは最終覚醒前20分以内に観測した照度の上昇幅。不明なら未設定。
 * カーテンの接続・予約状態も不明なら未設定。
 * 夜数はAI-5の規則別の表を使う（FB-02は平日2夜・休日1夜）。
 * FB-11が複数成立した場合はスコア上昇、規則性、目標達成の順に選ぶ。
 * 入力は呼び出し中だけ借用する。出力は呼び出し側が所有する。
 * 不正な引数・設定はNK_ERROR_ARGUMENT、不正な記録はNK_ERROR_FORMAT。
 * エラー時はout_resultを変更しない。表示・設定変更・動的確保は行わない。
 */
nk_result nk_feedback_evaluate_rules(const nk_feedback_rule_input *input,
                                     nk_feedback_rule_result *out_result);

#endif
