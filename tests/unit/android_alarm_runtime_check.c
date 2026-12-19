#include "android_alarm_events.h"
#include "android_alarm_runtime.h"
#include "android_bridge.h"
#include "unity.h"

#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_thread.h>
#include <stddef.h>

static int64_t s_elapsed_ms;
static int64_t s_utc_ms;
static nk_result s_elapsed_result;
static nk_result s_utc_result;
static nk_result s_stop_result;
static int s_stop_calls;
static int s_cancel_calls;
static int s_schedule_calls;
static int s_stopped_id;
static int s_scheduled_id;
static bool s_snooze_allowed;

void setUp(void);
void tearDown(void);

// OS時計の代わりに、テストで指定した経過時間を返す。
nk_result nk_android_bridge_alarm_elapsed_ms(int64_t *out_ms) {
    if (s_elapsed_result == NK_OK) {
        *out_ms = s_elapsed_ms;
        return NK_OK;
    }

    return s_elapsed_result;
}

// UTC時計の代わりに、テストで指定した日時を返す。
nk_result nk_android_bridge_alarm_utc_ms(int64_t *out_ms) {
    if (s_utc_result == NK_OK) {
        *out_ms = s_utc_ms;
        return NK_OK;
    }

    return s_utc_result;
}

// 音を出さず、鳴動停止の対象IDと回数を記録する。
nk_result nk_android_bridge_alarm_ringing_stop(int id) {
    ++s_stop_calls;
    s_stopped_id = id;
    return s_stop_result;
}

// 通常予約を取り消していないことを確認する。
nk_result nk_android_bridge_alarm_cancel(int id) {
    TEST_ASSERT_TRUE(id == NK_ANDROID_USER_SNOOZE_ID || id == NK_ANDROID_AUTO_SNOOZE_ID);

    ++s_cancel_calls;
    return NK_OK;
}

// 実際の予約の代わりに、専用IDと次回のスヌーズ可否を記録する。
nk_result nk_android_bridge_alarm_schedule(int id, int64_t at_ms, bool allowed, const char *title,
                                           const char *body) {
    (void)at_ms;
    (void)title;
    (void)body;

    ++s_schedule_calls;
    s_scheduled_id = id;
    s_snooze_allowed = allowed;
    return NK_OK;
}

// テストだけの初期化で、前のテストの受信箱と制御を解除する。
void setUp(void) {
    nk_android_alarm_runtime_reset_for_test();

    s_elapsed_ms = 500;
    s_utc_ms = 1060000;
    s_elapsed_result = NK_OK;
    s_utc_result = NK_OK;
    s_stop_result = NK_OK;
    s_stop_calls = 0;
    s_cancel_calls = 0;
    s_schedule_calls = 0;
    s_stopped_id = 0;
    s_scheduled_id = 0;
    s_snooze_allowed = false;

    nk_alarm_settings settings = nk_alarm_settings_default();
    nk_android_alarm_runtime_configure(&settings);
}

// Unityが各テストの後に呼ぶ。起動したスレッドは各テスト内で終了を待つ。
void tearDown(void) {
}

// 1回使用済みで、UTC1300000ミリ秒に再鳴動する保存値を作る。
static nk_alarm_checkpoint saved_wait(int base_id) {
    return (nk_alarm_checkpoint){.version = NK_ALARM_CHECKPOINT_VERSION,
                                 .alarm_id = base_id,
                                 .state = NK_ALARM_SNOOZED,
                                 .used_count = 1,
                                 .max_count = 3,
                                 .snooze_min = 5,
                                 .deadline_utc_ms = 1300000,
                                 .saved_utc_ms = 1000000};
}

// 復元した回数とUTC期限を、通常IDへ対応付けて書き出せることを確認する。
static void test_restore_and_export_keep_base_id(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(80001);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80002, &checkpoint));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);

    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, snapshot.alarm.used_count);
    TEST_ASSERT_TRUE(snapshot.busy);
    TEST_ASSERT_EQUAL_INT64(1300000, snapshot.next_utc_ms);

    nk_alarm_checkpoint exported;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_export(80002, &exported));
    TEST_ASSERT_EQUAL_INT(80001, exported.alarm_id);
    TEST_ASSERT_EQUAL_INT64(1300000, exported.deadline_utc_ms);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);
}

// 再鳴動後も使用回数を引き継ぎ、残り2回だけ再予約することを確認する。
static void test_restored_snooze_still_has_limit(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(80001);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80002, &checkpoint));

    s_utc_ms = 1300000;
    s_elapsed_ms = 240500;

    for (int used = 2; used <= 3; ++used) {
        TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80002, 0, s_elapsed_ms));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80002));

        nk_android_alarm_snapshot snapshot;
        nk_android_alarm_runtime_snapshot(&snapshot);

        TEST_ASSERT_EQUAL_INT(used, snapshot.alarm.used_count);
        TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, snapshot.alarm.state);

        s_utc_ms += 300000;
        s_elapsed_ms += 300000;
    }

    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80002, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);

    TEST_ASSERT_FALSE(snapshot.can_snooze);
    TEST_ASSERT_FALSE(s_snooze_allowed);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80002));
    TEST_ASSERT_EQUAL_INT(2, s_schedule_calls);
    TEST_ASSERT_EQUAL_INT(80002, s_scheduled_id);
}

// 期限切れは停止し、同じ保存値で再び開始できないことを確認する。
static void test_expired_restore_stops_and_rejects_replay(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(80001);
    s_utc_ms = 1900000;
    s_elapsed_ms = 0;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80002, &checkpoint));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    TEST_ASSERT_EQUAL_INT(1, s_cancel_calls);
    TEST_ASSERT_EQUAL_INT(80002, s_stopped_id);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_NOT_RUNNING,
                          nk_android_alarm_runtime_restore(80002, &checkpoint));

    nk_alarm_checkpoint exported;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_export(80001, &exported));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, exported.state);
}

// 新しい通常アラームの到来では、新しい1回分として使用回数を初期化する。
static void test_new_regular_alarm_starts_new_count(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(80001);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80002, &checkpoint));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));

    s_utc_ms += 86400000;
    s_elapsed_ms += 86400000;

    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);

    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(0, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(3, snapshot.alarm.max_count);
}

// 別のアラームや、再鳴動に通常IDを使った保存値を拒否することを確認する。
static void test_mismatched_ids_are_rejected(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(80001);

    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_alarm_runtime_restore(80003, &checkpoint));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_alarm_runtime_restore(80001, &checkpoint));

    nk_alarm_checkpoint marker = {.version = 99};

    TEST_ASSERT_EQUAL_INT(NK_ERROR_NOT_RUNNING, nk_android_alarm_runtime_export(80002, &marker));
    TEST_ASSERT_EQUAL_INT(99, marker.version);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);
}

// 状態不明の通知を停止した場合も、古い保存値で再開しないことを確認する。
static void test_cold_stop_blocks_old_restore(void) {
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));

    nk_alarm_checkpoint checkpoint = saved_wait(80001);

    TEST_ASSERT_EQUAL_INT(NK_ERROR_NOT_RUNNING,
                          nk_android_alarm_runtime_restore(80002, &checkpoint));

    nk_alarm_checkpoint exported;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_export(80001, &exported));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, exported.state);
    TEST_ASSERT_EQUAL_INT64(0, exported.deadline_utc_ms);
    TEST_ASSERT_EQUAL_INT(80001, exported.alarm_id);
}

// 自動モードでも通常予約201を取り消さず、実際の再鳴動IDを停止することを確認する。
static void test_automode_stops_snooze_notification(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(201);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80003, &checkpoint));

    s_utc_ms = 1300000;
    s_elapsed_ms = 240500;

    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80003, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(201));

    TEST_ASSERT_EQUAL_INT(80003, s_stopped_id);
    TEST_ASSERT_EQUAL_INT(0, s_cancel_calls);
}

// 停止が失敗した状態を保存せず、再試行の成功後に書き出せることを確認する。
static void test_failed_stop_is_not_exported(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(80001);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80002, &checkpoint));

    s_stop_result = NK_ERROR_IO;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));

    nk_alarm_checkpoint marker = {.version = 99};

    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_alarm_runtime_export(80001, &marker));
    TEST_ASSERT_EQUAL_INT(99, marker.version);

    s_stop_result = NK_OK;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_export(80001, &marker));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, marker.state);
}

// 時計の取得失敗や不正な形式で、復元済みの扱いにならないことを確認する。
static void test_clock_and_record_errors_leave_slot_unused(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(80001);

    s_utc_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_alarm_runtime_restore(80002, &checkpoint));

    s_utc_result = NK_OK;
    s_elapsed_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_IO, nk_android_alarm_runtime_restore(80002, &checkpoint));

    s_elapsed_result = NK_OK;
    checkpoint.version = 99;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_alarm_runtime_restore(80002, &checkpoint));

    checkpoint.version = NK_ALARM_CHECKPOINT_VERSION;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80002, &checkpoint));
}

typedef struct restore_thread_data {
    const nk_alarm_checkpoint *checkpoint;
    SDL_Semaphore *gate;
    nk_result result;
} restore_thread_data;

// 同じ保存値を復元する要求を、別スレッドから送る。
static int SDLCALL restore_thread(void *userdata) {
    restore_thread_data *data = userdata;
    SDL_WaitSemaphore(data->gate);
    data->result = nk_android_alarm_runtime_restore(80002, data->checkpoint);
    return 0;
}

// 同時に復元しても、一方だけが成功することを確認する。
static void test_parallel_restore_only_accepts_once(void) {
    nk_alarm_checkpoint checkpoint = saved_wait(80001);
    SDL_Semaphore *gate = SDL_CreateSemaphore(0);
    TEST_ASSERT_NOT_NULL(gate);

    restore_thread_data first_data = {
        .checkpoint = &checkpoint, .gate = gate, .result = NK_ERROR_IO};
    restore_thread_data second_data = {
        .checkpoint = &checkpoint, .gate = gate, .result = NK_ERROR_IO};

    SDL_Thread *first = SDL_CreateThread(restore_thread, "restore-first", &first_data);
    SDL_Thread *second = SDL_CreateThread(restore_thread, "restore-second", &second_data);

    bool first_created = first != NULL;
    bool second_created = second != NULL;

    SDL_SignalSemaphore(gate);
    SDL_SignalSemaphore(gate);

    if (first != NULL) {
        SDL_WaitThread(first, NULL);
        first = NULL;
    }

    if (second != NULL) {
        SDL_WaitThread(second, NULL);
        second = NULL;
    }

    SDL_DestroySemaphore(gate);

    TEST_ASSERT_TRUE(first_created);
    TEST_ASSERT_TRUE(second_created);
    TEST_ASSERT_TRUE((first_data.result == NK_OK && second_data.result == NK_ERROR_NOT_RUNNING) ||
                     (second_data.result == NK_OK && first_data.result == NK_ERROR_NOT_RUNNING));
}

// 予約ID・使用回数・失敗時の保護と、並行する復元要求を確認する。
int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_restore_and_export_keep_base_id);
    RUN_TEST(test_restored_snooze_still_has_limit);
    RUN_TEST(test_expired_restore_stops_and_rejects_replay);
    RUN_TEST(test_new_regular_alarm_starts_new_count);
    RUN_TEST(test_mismatched_ids_are_rejected);
    RUN_TEST(test_cold_stop_blocks_old_restore);
    RUN_TEST(test_automode_stops_snooze_notification);
    RUN_TEST(test_failed_stop_is_not_exported);
    RUN_TEST(test_clock_and_record_errors_leave_slot_unused);
    RUN_TEST(test_parallel_restore_only_accepts_once);

    return UNITY_END();
}
