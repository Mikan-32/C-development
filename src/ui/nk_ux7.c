#include "nk_ux7.h"

#include <stdio.h>
#include <string.h>

static const nk_ux7_state_meta k_ux7_states[NK_UX7_COUNT] = {
    {NK_UX7_EMPTY_FIRST, "ST-EMPTY-FIRST", "記録がまだない", NK_UI_HOME, false},
    {NK_UX7_EMPTY_DAY, "ST-EMPTY-DAY", "その日の記録がない", NK_UI_RECORD_DAY, false},
    {NK_UX7_SAVING, "ST-SAVING", "保存中", NK_UI_HOME, false},
    {NK_UX7_ANALYZING, "ST-ANALYZING", "分析中", NK_UI_HOME, false},
    {NK_UX7_ANALYSIS_FAILED, "ST-ANALYSIS-FAILED", "分析できなかった（Q11）", NK_UI_HOME, true},
    {NK_UX7_FAILED, "ST-FAILED", "取得できなかった（Q02・Q03）", NK_UI_HOME, true},
    {NK_UX7_INSUFFICIENT, "ST-INSUFFICIENT", "データ不足（Q05〜Q07）", NK_UI_RECORD_DETAIL, false},
    {NK_UX7_PARTIAL_GAP, "ST-PARTIAL-GAP", "一部の時間が取れていない（Q04・Q08・Q09）",
     NK_UI_RECORD_DETAIL, false},
    {NK_UX7_NOT_ENOUGH_NIGHTS, "ST-NOT-ENOUGH-NIGHTS", "傾向を出すには夜が足りない（Q10）",
     NK_UI_RECORD_WEEK, false},
    {NK_UX7_TRACKING, "ST-TRACKING", "計測中", NK_UI_TRACKING, false},
    {NK_UX7_TRACKING_INTERRUPTED, "ST-TRACKING-INTERRUPTED", "計測が止まった", NK_UI_TRACKING,
     true},
    {NK_UX7_BATTERY_LOW, "ST-BATTERY-LOW", "電池が少ない", NK_UI_NIGHT, false},
    {NK_UX7_PERM_MIC, "ST-PERM-MIC", "マイクの許可がない", NK_UI_NIGHT, false},
    {NK_UX7_PERM_NOTIF, "ST-PERM-NOTIF", "通知の許可がない", NK_UI_NIGHT, false},
    {NK_UX7_PERM_EXACT_ALARM, "ST-PERM-EXACT-ALARM", "正確なアラームの許可がない",
     NK_UI_ALARM_SETTINGS, true},
    {NK_UX7_PERM_FSI, "ST-PERM-FSI", "全画面通知の許可がない", NK_UI_ALARM_SETTINGS, false},
    {NK_UX7_CURTAIN_CHECKING, "ST-CURTAIN-CHECKING", "カーテンの状態の取得中", NK_UI_BEDROOM,
     false},
    {NK_UX7_CURTAIN_PENDING, "ST-CURTAIN-PENDING", "カーテン依頼中", NK_UI_BEDROOM, false},
    {NK_UX7_CURTAIN_OK, "ST-CURTAIN-OK", "カーテン成功（確認済み）", NK_UI_BEDROOM, false},
    {NK_UX7_CURTAIN_FAILED, "ST-CURTAIN-FAILED", "カーテン操作失敗", NK_UI_BEDROOM, true},
    {NK_UX7_CURTAIN_UNCONFIRMED, "ST-CURTAIN-UNCONFIRMED", "カーテン未確認", NK_UI_BEDROOM, true},
    {NK_UX7_CURTAIN_OFFLINE, "ST-CURTAIN-OFFLINE", "カーテン接続切れ", NK_UI_BEDROOM, true},
    {NK_UX7_CURTAIN_AUTH, "ST-CURTAIN-AUTH", "カーテン認証エラー", NK_UI_CURTAIN_CONNECT, true},
    {NK_UX7_AUTO_PAUSED, "ST-AUTO-PAUSED", "自動モードの一時停止", NK_UI_BEDROOM, true},
};

/* AI-2 3 章と完全一致する文言テーブル（Q01〜Q11） */
static const nk_ai2_reason_info k_ai2_reasons[11] = {
    {1, NK_ANALYSIS_Q01, "Q01", "マイクの許可なし",
     "マイクを使わずに計測しました。いびきは記録していません", "", "設定でマイクを許可する", true},
    {2, NK_ANALYSIS_Q02, "Q02", "加速度センサーを使えない",
     "この端末では体の動きを計測できませんでした", "", "端末を再起動して、もう一度試す", false},
    {3, NK_ANALYSIS_Q03, "Q03", "計測が短い", "計測が 30 分より短かったため、分析していません", "",
     "次の夜も計測する", false},
    {4, NK_ANALYSIS_Q04, "Q04", "計測が途中で止まった",
     "3:10〜4:40 は計測できていません（アプリが停止しました）", "", "電池の最適化の設定を見直す",
     true},
    {5, NK_ANALYSIS_Q05, "Q05", "取れた割合が少ない",
     "計測できた時間が全体の 7 割に届きませんでした", "", "充電しながら計測する", false},
    {6, NK_ANALYSIS_Q06, "Q06", "有効な計測が短い",
     "計測できた時間が 3 時間に届かなかったため、参考値です", "", "", false},
    {7, NK_ANALYSIS_Q07, "Q07", "ベッドの上にない疑い", "スマホがベッドの上にないようでした",
     "枕元のマットレスの上に置く", "置き方を確かめる", true},
    {8, NK_ANALYSIS_Q08, "Q08", "マイクを使えなかった時間",
     "通話などでマイクが使えない時間がありました", "", "", false},
    {9, NK_ANALYSIS_Q09, "Q09", "電池が少なく停止", "電池が残り 5% になったため、計測を止めました",
     "", "充電しながら計測する", false},
    {10, NK_ANALYSIS_Q10, "Q10", "夜の数が足りない", "傾向は 3 夜分の記録がそろうと表示されます",
     "", "続けて計測する", false},
    {11, NK_ANALYSIS_Q11, "Q11", "分析のエラー",
     "分析を完了できませんでした。データは保存されています", "", "もう一度分析する", true},
};

const nk_ux7_state_meta *nk_ux7_state_info(nk_ux7_state_id id) {
    if ((int)id < 0 || (int)id >= (int)NK_UX7_COUNT) {
        return NULL;
    }
    return &k_ux7_states[id];
}

nk_ux7_state_id nk_ux7_state_from_code(const char *code) {
    if (code == NULL || code[0] == '\0') {
        return NK_UX7_NONE;
    }
    for (int i = 0; i < (int)NK_UX7_COUNT; i++) {
        if (strcmp(k_ux7_states[i].code, code) == 0) {
            return k_ux7_states[i].id;
        }
    }
    return NK_UX7_NONE;
}

const nk_ai2_reason_info *nk_ux7_reason_info(int q_num) {
    if (q_num < 1 || q_num > 11) {
        return NULL;
    }
    return &k_ai2_reasons[q_num - 1];
}

int nk_ux7_pick_primary_reason(nk_ux7_state_id state, unsigned int reason_bits) {
    switch (state) {
    case NK_UX7_ANALYSIS_FAILED:
        return (reason_bits & NK_ANALYSIS_Q11) != 0 ? 11 : 11;
    case NK_UX7_FAILED:
        if ((reason_bits & NK_ANALYSIS_Q02) != 0) {
            return 2;
        }
        if ((reason_bits & NK_ANALYSIS_Q03) != 0) {
            return 3;
        }
        return 3;
    case NK_UX7_INSUFFICIENT:
        /* AI-2 3.2：Q07 → Q05 → Q06 の順 */
        if ((reason_bits & NK_ANALYSIS_Q07) != 0) {
            return 7;
        }
        if ((reason_bits & NK_ANALYSIS_Q05) != 0) {
            return 5;
        }
        if ((reason_bits & NK_ANALYSIS_Q06) != 0) {
            return 6;
        }
        return 7;
    case NK_UX7_PARTIAL_GAP:
        if ((reason_bits & NK_ANALYSIS_Q04) != 0) {
            return 4;
        }
        if ((reason_bits & NK_ANALYSIS_Q08) != 0) {
            return 8;
        }
        if ((reason_bits & NK_ANALYSIS_Q09) != 0) {
            return 9;
        }
        return 4;
    case NK_UX7_NOT_ENOUGH_NIGHTS:
        return 10;
    default:
        return 0;
    }
}

void nk_ux7_format_q04(const char *start_hm, const char *end_hm, bool service_killed, char *buf,
                       size_t buf_size) {
    if (buf == NULL || buf_size == 0) {
        return;
    }
    const char *s = (start_hm != NULL && start_hm[0] != '\0') ? start_hm : "3:10";
    const char *e = (end_hm != NULL && end_hm[0] != '\0') ? end_hm : "4:40";
    if (service_killed) {
        (void)snprintf(buf, buf_size, "%s〜%s は計測できていません（アプリが停止しました）", s, e);
    } else {
        (void)snprintf(buf, buf_size, "%s〜%s は計測できていません", s, e);
    }
}

const char *nk_ux7_curtain_reason_text(nk_curtain_api_error err) {
    switch (err) {
    case NK_CURTAIN_API_ERR_NETWORK:
        return "インターネットにつながりません";
    case NK_CURTAIN_API_ERR_AUTH:
        return "接続の設定を確かめてください（トークン・シークレット・端末の時刻）";
    case NK_CURTAIN_API_ERR_RATE_LIMIT:
        return "今日の操作回数の上限に達しました";
    case NK_CURTAIN_API_ERR_DEVICE:
    case NK_CURTAIN_API_ERR_PARSE:
    default:
        return "カーテンが応答しません（ハブがオフラインの可能性があります）";
    }
}
