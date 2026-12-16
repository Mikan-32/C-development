/*
 * 偽 SwitchBot サーバー（scripts/fake_switchbot_server.py）に対する結合検証プローブ
 * 完了条件：「偽サーバーの失敗・未確認が『成功』と表示されない」を自動検証する
 */
#include "curtain.h"
#include "curtain_api.h"
#include "nk_db.h"
#include "nk_events.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int assert_not_success(const nk_curtain_snapshot *snap, const char *label) {
    if (snap->op_state == NK_CURTAIN_OP_CONFIRMED) {
        fprintf(stderr, "[FAIL:%s] op_state must not be CONFIRMED\n", label);
        return 1;
    }
    if (strstr(snap->status_message, "開けました") != NULL ||
        strstr(snap->status_message, "閉めました") != NULL ||
        strstr(snap->status_message, "確認済み") != NULL ||
        strstr(snap->status_message, "成功") != NULL) {
        fprintf(stderr, "[FAIL:%s] failure/unconfirmed message contains success text: %s\n", label,
                snap->status_message);
        return 1;
    }
    return 0;
}

int main(int argc, char *argv[]) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <base_url> <ok|auth|device|unconfirmed|rate_limit>\n", argv[0]);
        return 2;
    }

    const char *base_url = argv[1];
    const char *mode = argv[2];
    const char *key = "fake_server_test_key";

    if (nk_db_open(":memory:", key, (int)strlen(key)) != 0) {
        fprintf(stderr, "[FAIL] nk_db_open failed\n");
        return 1;
    }
    if (nk_curtain_init() != NK_OK) {
        fprintf(stderr, "[FAIL] nk_curtain_init failed\n");
        nk_db_close();
        return 1;
    }

    nk_curtain_set_timing_ms(50, 250, 50, 50);
    if (nk_curtain_set_base_url(base_url) != NK_OK) {
        fprintf(stderr, "[FAIL] nk_curtain_set_base_url failed\n");
        nk_curtain_deinit();
        nk_db_close();
        return 1;
    }

    int rc = 0;
    nk_curtain_api_device devs[4];
    size_t count = 0;
    nk_curtain_snapshot snap;

    if (strcmp(mode, "ok") == 0) {
        nk_result conn_rc =
            nk_curtain_connect("test_token_1234", "test_secret_5678", devs, 4, &count);
        if (conn_rc != NK_OK || count == 0) {
            nk_curtain_get_snapshot(&snap);
            fprintf(stderr, "[FAIL:ok] connect failed rc=%d count=%zu err=%d msg=%s\n",
                    (int)conn_rc, count, (int)snap.last_api_error, snap.status_message);
            rc = 1;
        } else if (nk_curtain_open_sync() != NK_OK) {
            fprintf(stderr, "[FAIL:ok] open_sync failed\n");
            rc = 1;
        } else {
            nk_curtain_get_snapshot(&snap);
            if (snap.op_state != NK_CURTAIN_OP_CONFIRMED ||
                strstr(snap.status_message, "開けました") == NULL) {
                fprintf(stderr, "[FAIL:ok] unexpected state=%d msg=%s\n", (int)snap.op_state,
                        snap.status_message);
                rc = 1;
            }
        }
    } else if (strcmp(mode, "auth") == 0) {
        nk_result conn_rc =
            nk_curtain_connect("bad_token_1234", "bad_secret_5678", devs, 4, &count);
        nk_curtain_get_snapshot(&snap);
        if (conn_rc == NK_OK || snap.last_api_error != NK_CURTAIN_API_ERR_AUTH ||
            strstr(snap.status_message, "トークンかシークレットが違うか") == NULL) {
            fprintf(stderr, "[FAIL:auth] connect err=%d msg=%s\n", (int)snap.last_api_error,
                    snap.status_message);
            rc = 1;
        }
        (void)nk_curtain_select_device("CURTAIN3-001", "寝室カーテン");
        if (nk_curtain_open_sync() == NK_OK) {
            fprintf(stderr, "[FAIL:auth] open_sync unexpectedly succeeded\n");
            rc = 1;
        }
        nk_curtain_get_snapshot(&snap);
        if (snap.op_state != NK_CURTAIN_OP_FAILED || !snap.failure_unseen ||
            assert_not_success(&snap, "auth") != 0) {
            rc = 1;
        }
    } else if (strcmp(mode, "device") == 0) {
        (void)nk_curtain_connect("test_token_1234", "test_secret_5678", devs, 4, &count);
        (void)nk_curtain_select_device("CURTAIN3-001", "寝室カーテン");
        if (nk_curtain_open_sync() == NK_OK) {
            fprintf(stderr, "[FAIL:device] open_sync unexpectedly succeeded\n");
            rc = 1;
        }
        nk_curtain_get_snapshot(&snap);
        if (snap.op_state != NK_CURTAIN_OP_FAILED || snap.conn_state != NK_CURTAIN_CONN_OFFLINE ||
            !snap.failure_unseen || strstr(snap.status_message, "カーテンが応答しません") == NULL ||
            assert_not_success(&snap, "device") != 0) {
            fprintf(stderr, "[FAIL:device] op=%d conn=%d msg=%s\n", (int)snap.op_state,
                    (int)snap.conn_state, snap.status_message);
            rc = 1;
        }
    } else if (strcmp(mode, "unconfirmed") == 0) {
        if (nk_curtain_connect("test_token_1234", "test_secret_5678", devs, 4, &count) != NK_OK) {
            fprintf(stderr, "[FAIL:unconfirmed] connect failed\n");
            rc = 1;
        } else {
            if (nk_curtain_open_sync() == NK_OK) {
                fprintf(stderr, "[FAIL:unconfirmed] open_sync unexpectedly confirmed\n");
                rc = 1;
            }
            nk_curtain_get_snapshot(&snap);
            if (snap.op_state != NK_CURTAIN_OP_UNCONFIRMED || !snap.failure_unseen ||
                strstr(snap.status_message, "確認できませんでした") == NULL ||
                assert_not_success(&snap, "unconfirmed") != 0) {
                fprintf(stderr, "[FAIL:unconfirmed] op=%d msg=%s\n", (int)snap.op_state,
                        snap.status_message);
                rc = 1;
            }
            /* 「状態を確かめる」を押しても moving=true の間は絶対に CONFIRMED にならない */
            (void)nk_curtain_refresh_status();
            nk_curtain_get_snapshot(&snap);
            if (snap.op_state != NK_CURTAIN_OP_UNCONFIRMED ||
                assert_not_success(&snap, "unconfirmed_refresh") != 0) {
                fprintf(stderr, "[FAIL:unconfirmed] refresh falsely confirmed\n");
                rc = 1;
            }
        }
    } else if (strcmp(mode, "rate_limit") == 0) {
        (void)nk_curtain_connect("test_token_1234", "test_secret_5678", devs, 4, &count);
        (void)nk_curtain_select_device("CURTAIN3-001", "寝室カーテン");
        if (nk_curtain_open_sync() == NK_OK) {
            fprintf(stderr, "[FAIL:rate_limit] open_sync unexpectedly succeeded\n");
            rc = 1;
        }
        nk_curtain_get_snapshot(&snap);
        if (snap.op_state != NK_CURTAIN_OP_FAILED ||
            snap.last_api_error != NK_CURTAIN_API_ERR_RATE_LIMIT || !snap.failure_unseen ||
            strstr(snap.status_message, "今日の操作回数の上限に達しました") == NULL ||
            assert_not_success(&snap, "rate_limit") != 0) {
            fprintf(stderr, "[FAIL:rate_limit] op=%d err=%d msg=%s\n", (int)snap.op_state,
                    (int)snap.last_api_error, snap.status_message);
            rc = 1;
        }
    } else {
        fprintf(stderr, "Unknown mode: %s\n", mode);
        rc = 2;
    }

    nk_curtain_deinit();
    nk_db_close();
    return rc;
}
