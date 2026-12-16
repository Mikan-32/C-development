/*
 * UX-7 全 24 状態と AI-2 理由コード（Q01〜Q11）・カーテン失敗理由の定義
 */
#ifndef NK_UX7_H
#define NK_UX7_H

#include "curtain_api.h"
#include "quality.h"
#include "ui.h"

#include <stdbool.h>
#include <stddef.h>

/* UX-7 状態一覧の全 24 ID（docs/ux/UX-7_states.md 2 章と完全一致） */
typedef enum nk_ux7_state_id {
    NK_UX7_NONE = -1,
    NK_UX7_EMPTY_FIRST = 0,      /* ST-EMPTY-FIRST */
    NK_UX7_EMPTY_DAY,            /* ST-EMPTY-DAY */
    NK_UX7_SAVING,               /* ST-SAVING */
    NK_UX7_ANALYZING,            /* ST-ANALYZING */
    NK_UX7_ANALYSIS_FAILED,      /* ST-ANALYSIS-FAILED (Q11) */
    NK_UX7_FAILED,               /* ST-FAILED (Q02, Q03) */
    NK_UX7_INSUFFICIENT,         /* ST-INSUFFICIENT (Q05〜Q07) */
    NK_UX7_PARTIAL_GAP,          /* ST-PARTIAL-GAP (Q04, Q08, Q09) */
    NK_UX7_NOT_ENOUGH_NIGHTS,    /* ST-NOT-ENOUGH-NIGHTS (Q10) */
    NK_UX7_TRACKING,             /* ST-TRACKING */
    NK_UX7_TRACKING_INTERRUPTED, /* ST-TRACKING-INTERRUPTED */
    NK_UX7_BATTERY_LOW,          /* ST-BATTERY-LOW */
    NK_UX7_PERM_MIC,             /* ST-PERM-MIC */
    NK_UX7_PERM_NOTIF,           /* ST-PERM-NOTIF */
    NK_UX7_PERM_EXACT_ALARM,     /* ST-PERM-EXACT-ALARM */
    NK_UX7_PERM_FSI,             /* ST-PERM-FSI */
    NK_UX7_CURTAIN_CHECKING,     /* ST-CURTAIN-CHECKING */
    NK_UX7_CURTAIN_PENDING,      /* ST-CURTAIN-PENDING */
    NK_UX7_CURTAIN_OK,           /* ST-CURTAIN-OK */
    NK_UX7_CURTAIN_FAILED,       /* ST-CURTAIN-FAILED */
    NK_UX7_CURTAIN_UNCONFIRMED,  /* ST-CURTAIN-UNCONFIRMED */
    NK_UX7_CURTAIN_OFFLINE,      /* ST-CURTAIN-OFFLINE */
    NK_UX7_CURTAIN_AUTH,         /* ST-CURTAIN-AUTH */
    NK_UX7_AUTO_PAUSED,          /* ST-AUTO-PAUSED */
    NK_UX7_COUNT
} nk_ux7_state_id;

typedef struct nk_ux7_state_meta {
    nk_ux7_state_id id;
    const char *code;            /* 例: "ST-ANALYSIS-FAILED" */
    const char *jp_name;         /* 例: "分析できなかった（Q11）" */
    nk_ui_screen default_screen; /* 代表して表示する画面 */
    bool persistent_failure;     /* ユーザーが見るまで残す失敗・未確認状態か */
} nk_ux7_state_meta;

/* AI-2 3 章の理由コード定義（Q01〜Q11） */
typedef struct nk_ai2_reason_info {
    int q_num;             /* 1〜11 */
    unsigned int bit;      /* NK_ANALYSIS_Q01〜NK_ANALYSIS_Q11 */
    const char *code;      /* "Q01"〜"Q11" */
    const char *name;      /* 理由の名前 */
    const char *message;   /* 画面の文言（AI-2 3 章と一致） */
    const char *detail;    /* 補足（任意、なければ ""） */
    const char *next_text; /* 次の行動（出さない場合は ""） */
    bool action_is_button; /* AI-2 3.3：true=ボタン、false=文だけ/出さない */
} nk_ai2_reason_info;

/* UX-7 状態メタ情報の取得・ID 文字列からの逆引き */
const nk_ux7_state_meta *nk_ux7_state_info(nk_ux7_state_id id);
nk_ux7_state_id nk_ux7_state_from_code(const char *code);

/* AI-2 理由コード（1〜11）の情報を取得する（範囲外は NULL） */
const nk_ai2_reason_info *nk_ux7_reason_info(int q_num);

/* AI-2 3.2：理由が複数あるとき、帯に出す最初の 1 つを優先順で選ぶ（該当なしは 0） */
int nk_ux7_pick_primary_reason(nk_ux7_state_id state, unsigned int reason_bits);

/* AI-2 3 章の Q04 文言を生成する（SERVICE_KILLED
 * の最後の区間のみ「（アプリが停止しました）」を付与）
 */
void nk_ux7_format_q04(const char *start_hm, const char *end_hm, bool service_killed, char *buf,
                       size_t buf_size);

/* UX-7 3 章：カーテンの失敗理由の文言を返す */
const char *nk_ux7_curtain_reason_text(nk_curtain_api_error err);

#endif /* NK_UX7_H */
