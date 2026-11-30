#ifndef NK_FEEDBACK_TEMPLATES_H
#define NK_FEEDBACK_TEMPLATES_H

#define NK_FB_RULE_COUNT 13

typedef enum nk_feedback_rule {
    NK_FB_RULE_NONE = 0,
    NK_FB_RULE_01,
    NK_FB_RULE_02,
    NK_FB_RULE_03,
    NK_FB_RULE_04,
    NK_FB_RULE_05,
    NK_FB_RULE_06,
    NK_FB_RULE_07,
    NK_FB_RULE_08,
    NK_FB_RULE_09,
    NK_FB_RULE_10,
    NK_FB_RULE_11,
    NK_FB_RULE_12,
    NK_FB_RULE_13
} nk_feedback_rule;

typedef enum nk_feedback_variant {
    NK_FB_VARIANT_DEFAULT = 0,
    NK_FB_VARIANT_SCORE_UP,
    NK_FB_VARIANT_REGULAR,
    NK_FB_VARIANT_TARGET
} nk_feedback_variant;

typedef struct nk_feedback_evidence_template {
    const char *name;
    const char *value;
} nk_feedback_evidence_template;

typedef struct nk_feedback_template {
    nk_feedback_rule rule;
    nk_feedback_variant variant;
    const char *rule_id;
    int priority;
    const char *title;
    const char *body;
    nk_feedback_evidence_template evidence[3];
    const char *steps[3];
} nk_feedback_template;

/*
 * AI-5の文型を取得する。{...}は後で本人の記録から差し込む値。
 * FB-11はSCORE_UP/REGULAR/TARGETを指定し、ほかはDEFAULTを指定する。
 * 未定義の規則・組み合わせにはNULLを返す。
 * 戻り値と文字列は静的な読み取り専用データ。変更・解放しない。
 * evidenceの空きはname/valueともNULL、stepsの空きはNULL。
 * この関数は判定・表示履歴の更新・設定変更を行わない。
 */
const nk_feedback_template *nk_feedback_get_template(nk_feedback_rule rule,
                                                     nk_feedback_variant variant);

#endif
