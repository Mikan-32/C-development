#include "android_accel.h"
#include "android_alarm_events.h"
#include "android_alarm_runtime.h"
#include "android_bridge.h"
#include "android_night_service.h"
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
static bool s_checkpoint_supported;
static nk_result s_write_result;
static nk_result s_schedule_result;
static nk_result s_cancel_result;
static nk_alarm_checkpoint s_checkpoint;
static int s_write_calls;
static int s_operation_order;
static int s_write_order;
static int s_schedule_order;
static int s_stop_order;
static nk_result s_read_result;
static int s_read_calls;
static nk_alarm_checkpoint s_saved_checkpoints[2];
static bool s_saved_present[2];
static int s_measurement_stop_calls;
static int s_playback_stop_calls;
static int s_notice_calls;
static nk_result s_notice_result;

void setUp(void);
void tearDown(void);

// 計測を動かさず、アラームによる終了要求を記録する。
void nk_android_accel_request_alarm_stop(void) {
    TEST_ASSERT_TRUE(s_stop_calls > 0);
    ++s_measurement_stop_calls;
}

// 音声スレッドへ渡す停止要求だけを記録する。
void nk_android_bridge_request_playback_stop(void) {
    ++s_playback_stop_calls;
}

// 通知を表示せず、お知らせの種類・対象・文面を確認する。
nk_result nk_android_bridge_post_notice(int kind, int id, const char *title, const char *body) {
    TEST_ASSERT_EQUAL_INT(0, kind);
    TEST_ASSERT_TRUE(id == 80001 || id == 201);
    TEST_ASSERT_EQUAL_STRING("アラームを止めました", title);
    TEST_ASSERT_EQUAL_STRING("10分間操作がなかったため、自動で止めました。", body);
    ++s_notice_calls;
    return s_notice_result;
}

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

// 音を出さず、鳴動停止の対象ID・回数・呼び出し順を記録する。
nk_result nk_android_bridge_alarm_ringing_stop(int id) {
    ++s_stop_calls;
    s_stop_order = ++s_operation_order;
    s_stopped_id = id;
    return s_stop_result;
}

// 通常予約を取り消していないことと、取り消し失敗時の動作を確認する。
nk_result nk_android_bridge_alarm_cancel(int id) {
    TEST_ASSERT_TRUE(id == NK_ANDROID_USER_SNOOZE_ID || id == NK_ANDROID_AUTO_SNOOZE_ID);
    ++s_cancel_calls;
    return s_cancel_result;
}

// 実際の予約の代わりに、専用ID・スヌーズ可否・呼び出し順を記録する。
nk_result nk_android_bridge_alarm_schedule(int id, int64_t at_ms, bool allowed, const char *title,
                                           const char *body) {
    (void)at_ms;
    (void)title;
    (void)body;
    ++s_schedule_calls;
    s_schedule_order = ++s_operation_order;
    s_scheduled_id = id;
    s_snooze_allowed = allowed;
    return s_schedule_result;
}

// 保存先が接続されている状態を、テストから切り替える。
bool nk_android_bridge_alarm_checkpoint_supported(void) {
    return s_checkpoint_supported;
}

// 手動と自動モードの保存先を、別々の場所へ対応付ける。
static int saved_slot(int id) {
    return id == 80001 ? 0 : id == 201 ? 1 : -1;
}

// 保存済みの値を読み、未保存や読み込み失敗もテストから指定できるようにする。
nk_result nk_android_bridge_alarm_checkpoint_read(int id, nk_alarm_checkpoint *out_checkpoint) {
    ++s_read_calls;
    int slot = saved_slot(id);
    TEST_ASSERT_TRUE(slot >= 0);
    TEST_ASSERT_NOT_NULL(out_checkpoint);
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS];

    if (s_read_result == NK_OK && s_saved_present[slot] &&
        s_saved_checkpoints[slot].alarm_id == id &&
        nk_alarm_checkpoint_encode(&s_saved_checkpoints[slot], values,
                                   NK_ALARM_CHECKPOINT_FIELDS)) {
        *out_checkpoint = s_saved_checkpoints[slot];
        return NK_OK;
    }
    nk_result failure = s_saved_present[slot] ? NK_ERROR_IO : NK_ERROR_NOT_RUNNING;
    return s_read_result == NK_OK ? failure : s_read_result;
}

// 成功した保存値をIDごとに保持し、最後の保存値と呼び出し順も記録する。
nk_result nk_android_bridge_alarm_checkpoint_write(const nk_alarm_checkpoint *checkpoint) {
    ++s_write_calls;
    s_write_order = ++s_operation_order;
    int slot = checkpoint == NULL ? -1 : saved_slot(checkpoint->alarm_id);
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS];

    if (slot >= 0 && s_write_result == NK_OK &&
        nk_alarm_checkpoint_encode(checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS)) {
        s_saved_checkpoints[slot] = *checkpoint;
        s_saved_present[slot] = true;
        s_checkpoint = *checkpoint;
        return NK_OK;
    }
    return s_write_result == NK_OK ? NK_ERROR_ARGUMENT : s_write_result;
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
    s_checkpoint_supported = false;
    s_write_result = NK_OK;
    s_schedule_result = NK_OK;
    s_cancel_result = NK_OK;
    s_checkpoint = (nk_alarm_checkpoint){0};
    s_write_calls = 0;
    s_operation_order = 0;
    s_write_order = 0;
    s_schedule_order = 0;
    s_stop_order = 0;
    s_measurement_stop_calls = 0;
    s_playback_stop_calls = 0;
    s_notice_calls = 0;
    s_notice_result = NK_OK;

    s_read_result = NK_OK;
    s_read_calls = 0;
    for (int i = 0; i < 2; ++i) {
        s_saved_checkpoints[i] = (nk_alarm_checkpoint){0};
        s_saved_present[i] = false;
    }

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

// 使用回数と期限を保存し、その後で予約・鳴動停止することを確認する。
static void test_saved_before_reservation(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    s_write_calls = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(1, s_write_calls);
    TEST_ASSERT_EQUAL_INT(80001, s_checkpoint.alarm_id);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, s_checkpoint.state);
    TEST_ASSERT_EQUAL_INT(1, s_checkpoint.used_count);
    TEST_ASSERT_EQUAL_INT64(s_utc_ms + 300000, s_checkpoint.deadline_utc_ms);
    TEST_ASSERT_TRUE(s_write_order < s_schedule_order);
    TEST_ASSERT_TRUE(s_schedule_order < s_stop_order);
}

// 保存失敗なら予約も停止もせず、使用回数を増やさないことを確認する。
static void test_save_failure_leaves_ringing(void) {
    s_checkpoint_supported = true;
    s_write_result = NK_ERROR_IO;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    s_write_calls = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(0, snapshot.alarm.used_count);
    TEST_ASSERT_TRUE(snapshot.snooze_failed);
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_cancel_calls);

    s_write_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(1, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(2, s_write_calls);
}

// 保存先が未接続なら、従来どおり同じプロセス内で制御することを確認する。
static void test_storage_unavailable_keeps_process_control(void) {
    s_checkpoint_supported = false;
    TEST_ASSERT_FALSE(nk_android_bridge_alarm_checkpoint_supported());

    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(0, s_write_calls);
    TEST_ASSERT_EQUAL_INT(1, s_schedule_calls);
}

// 予約失敗時はメモリーの回数を増やさず、先行した保存値を巻き戻さない。
static void test_booking_failure_keeps_prepared_checkpoint(void) {
    s_checkpoint_supported = true;
    s_schedule_result = NK_ERROR_IO;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    s_write_calls = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(0, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(1, s_checkpoint.used_count);
    TEST_ASSERT_EQUAL_INT(1, s_write_calls);
    TEST_ASSERT_EQUAL_INT(1, s_cancel_calls);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);

    s_schedule_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(1, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(1, s_checkpoint.used_count);
}

// 鳴動停止に失敗しても、保存した回数を減らさないことを確認する。
static void test_mute_failure_keeps_prepared_checkpoint(void) {
    s_checkpoint_supported = true;
    s_stop_result = NK_ERROR_IO;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(0, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(1, s_checkpoint.used_count);
    TEST_ASSERT_EQUAL_INT(1, s_cancel_calls);
    TEST_ASSERT_TRUE(snapshot.snooze_failed);
}

// 予約取り消しの失敗中は、追加の保存や予約を行わないことを確認する。
static void test_cancel_failure_blocks_further_snooze(void) {
    s_checkpoint_supported = true;
    s_schedule_result = NK_ERROR_IO;
    s_cancel_result = NK_ERROR_IO;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    s_write_calls = 0;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_FALSE(snapshot.can_snooze);
    TEST_ASSERT_EQUAL_INT(1, s_write_calls);
    TEST_ASSERT_EQUAL_INT(1, s_schedule_calls);
    TEST_ASSERT_EQUAL_INT(1, s_checkpoint.used_count);
}

// 早く届いた再鳴動の予約し直しでは、保存する使用回数を増やさない。
static void test_early_snooze_keeps_saved_count(void) {
    s_checkpoint_supported = true;
    nk_alarm_checkpoint checkpoint = saved_wait(80001);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80002, &checkpoint));

    s_elapsed_ms += 500;
    s_utc_ms += 500;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80002, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    TEST_ASSERT_EQUAL_INT(1, s_checkpoint.used_count);
    TEST_ASSERT_EQUAL_INT64(1300000, s_checkpoint.deadline_utc_ms);
    TEST_ASSERT_EQUAL_INT(80002, s_scheduled_id);
    TEST_ASSERT_EQUAL_INT(80002, s_stopped_id);
    TEST_ASSERT_TRUE(s_write_order < s_schedule_order);
}

// 自動モードでは保存キー201、再予約ID80003を使い分けることを確認する。
static void test_automode_uses_base_storage_key(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(201, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(201));

    TEST_ASSERT_EQUAL_INT(201, s_checkpoint.alarm_id);
    TEST_ASSERT_EQUAL_INT(80003, s_scheduled_id);
    TEST_ASSERT_EQUAL_INT(1, s_checkpoint.used_count);
}

// Cのメモリーだけを失わせ、OS側の保存値は残してプロセス再作成を模擬する。
static void restart_with_saved_records(int64_t utc_ms) {
    nk_android_alarm_runtime_reset_for_test();
    s_elapsed_ms = 0;
    s_utc_ms = utc_ms;
    s_read_calls = 0;
    s_write_calls = 0;
    s_stop_calls = 0;
    s_cancel_calls = 0;
    s_schedule_calls = 0;
}

// 保存値から使用回数と上限を読み戻し、次の回数で予約することを確認する。
static void test_cold_snooze_loads_saved_count(void) {
    s_checkpoint_supported = true;
    s_saved_present[0] = true;
    s_saved_checkpoints[0] = saved_wait(80001);
    restart_with_saved_records(1300000);
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80002, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(3, snapshot.alarm.max_count);
    TEST_ASSERT_TRUE(snapshot.can_snooze);
    TEST_ASSERT_EQUAL_INT(1, s_read_calls);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80002));
    TEST_ASSERT_EQUAL_INT(2, s_saved_checkpoints[0].used_count);
    TEST_ASSERT_EQUAL_INT(1, s_read_calls);
}

// 停止記録を先に保存し、再作成後の遅れた通知でも再開しないことを確認する。
static void test_saved_stop_blocks_late_ring(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_saved_checkpoints[0].state);
    TEST_ASSERT_TRUE(s_write_order < s_stop_order);

    restart_with_saved_records(s_utc_ms - 1000);
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80002, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(80002, s_stopped_id);
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
}

// 記録なし・破損・読み込み失敗・時計の逆行では、追加スヌーズを許可しない。
static void test_unusable_records_only_allow_stop(void) {
    s_checkpoint_supported = true;
    for (int condition = 0; condition < 4; ++condition) {
        restart_with_saved_records(condition == 3 ? 999999 : 1300000);
        s_saved_checkpoints[0] = saved_wait(80001);
        s_saved_present[0] = condition != 0;
        s_read_result = condition == 2 ? NK_ERROR_IO : NK_OK;
        s_saved_checkpoints[0].version = condition == 1 ? 99 : NK_ALARM_CHECKPOINT_VERSION;
        TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80002, 0, s_elapsed_ms));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
        nk_android_alarm_snapshot snapshot;
        nk_android_alarm_runtime_snapshot(&snapshot);
        TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
        TEST_ASSERT_EQUAL_INT(0, snapshot.alarm.max_count);
        TEST_ASSERT_FALSE(snapshot.can_snooze);
    }
}

// 再鳴動期限から10分以上過ぎた記録は、停止して保存し直すことを確認する。
static void test_expired_disk_record_is_closed(void) {
    s_checkpoint_supported = true;
    s_saved_present[0] = true;
    s_saved_checkpoints[0] = saved_wait(80001);
    restart_with_saved_records(1900000);
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80002, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_saved_checkpoints[0].state);
    TEST_ASSERT_EQUAL_INT(80002, s_stopped_id);
}

// 保存に失敗しても鳴動を止め、停止記録だけを1秒後に再試行する。
static void test_stop_save_failure_retries_after_muting(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));

    // 開始・スヌーズの保存を除き、停止操作で増えた分を確認する。
    int writes_before_stop = s_write_calls;
    s_write_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, s_saved_checkpoints[0].state);
    TEST_ASSERT_EQUAL_INT(2, s_stop_calls);
    TEST_ASSERT_EQUAL_INT(writes_before_stop + 1, s_write_calls);

    s_write_result = NK_OK;
    s_elapsed_ms += 999;
    s_utc_ms += 999;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(writes_before_stop + 1, s_write_calls);

    ++s_elapsed_ms;
    ++s_utc_ms;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(writes_before_stop + 2, s_write_calls);
    TEST_ASSERT_EQUAL_INT(2, s_stop_calls);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_saved_checkpoints[0].state);
}

// 停止依頼後にOSの停止が失敗しても、新しいスヌーズは許可しない。
static void test_failed_stop_blocks_snooze(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    s_stop_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_TRUE(snapshot.stop_failed);
    TEST_ASSERT_FALSE(snapshot.can_snooze);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_saved_checkpoints[0].state);
}

// 未保存の停止記録が、後のスヌーズ保存を上書きしないことを確認する。
static void test_old_stop_retry_does_not_overwrite_new_snooze(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    s_write_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));

    s_elapsed_ms += 60000;
    s_utc_ms += 60000;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);

    s_write_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));
    s_elapsed_ms += 2000;
    s_utc_ms += 2000;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, s_saved_checkpoints[0].state);
    TEST_ASSERT_EQUAL_INT(1, s_saved_checkpoints[0].used_count);
}

// 状態不明の停止では古い記録を読み込まず、停止失敗中も復元を拒否する。
static void test_cold_stop_never_loads_old_state(void) {
    s_checkpoint_supported = true;
    s_saved_present[0] = true;
    nk_alarm_checkpoint old = saved_wait(80001);
    s_saved_checkpoints[0] = old;
    s_stop_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));
    TEST_ASSERT_EQUAL_INT(0, s_read_calls);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_saved_checkpoints[0].state);
    TEST_ASSERT_EQUAL_INT(NK_ERROR_NOT_RUNNING, nk_android_alarm_runtime_restore(80002, &old));

    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80002, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(0, s_read_calls);
}

// 自動モードの復元と停止で、手動アラームの保存値を変更しない。
static void test_disk_restore_keeps_manual_and_auto_separate(void) {
    s_checkpoint_supported = true;
    s_saved_present[0] = true;
    s_saved_present[1] = true;
    s_saved_checkpoints[0] = saved_wait(80001);
    s_saved_checkpoints[1] = saved_wait(201);
    restart_with_saved_records(1300000);
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80003, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(201));
    TEST_ASSERT_EQUAL_INT(80003, s_stopped_id);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_saved_checkpoints[1].state);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_SNOOZED, s_saved_checkpoints[0].state);
}

// 新しい通常アラームでは、前の保存値を読み込んで使用回数を引き継がない。
static void test_new_regular_does_not_load_old_record(void) {
    s_checkpoint_supported = true;
    s_saved_present[0] = true;
    s_saved_checkpoints[0] = saved_wait(80001);
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(0, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(0, s_read_calls);
}

// 予約取り消しの失敗で鳴動停止を省略せず、手動の再試行も許可する。
static void test_cancel_failure_still_requests_mute(void) {
    s_checkpoint_supported = true;
    nk_alarm_checkpoint checkpoint = saved_wait(80001);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_restore(80002, &checkpoint));
    s_cancel_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));
    TEST_ASSERT_EQUAL_INT(1, s_stop_calls);
    TEST_ASSERT_EQUAL_INT(80002, s_stopped_id);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, s_saved_checkpoints[0].state);

    s_cancel_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
}

// 通常起動などでは、アラームIDが渡されても保存値を読まない。
static void test_other_launch_reasons_do_nothing(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(0, 80001));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(2, 80002));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(3, -1));
    TEST_ASSERT_EQUAL_INT(NK_ERROR_ARGUMENT, nk_android_alarm_runtime_on_launch(1, 202));
    TEST_ASSERT_EQUAL_INT(0, s_read_calls);
    TEST_ASSERT_EQUAL_INT(0, s_write_calls);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);
}

// 動作中のアラームを開き直しても、10分の期限を延長しない。
static void test_repeated_launch_does_not_extend_timeout(void) {
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    s_elapsed_ms += 300000;
    s_utc_ms += 300000;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(1, 80001));
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);

    s_elapsed_ms += 300000;
    s_utc_ms += 300000;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(1, 80001));
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, s_stop_calls);
}

// 通常アラームの保存期限を、プロセス再作成後の起動でも引き継ぐ。
static void test_regular_launch_restores_original_deadline(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, s_saved_checkpoints[0].state);
    TEST_ASSERT_EQUAL_INT(0, s_saved_checkpoints[0].used_count);

    int64_t deadline_utc_ms = s_saved_checkpoints[0].deadline_utc_ms;
    restart_with_saved_records(s_utc_ms + 60000);
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(1, 80001));
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(3, snapshot.alarm.max_count);

    s_elapsed_ms = deadline_utc_ms - s_utc_ms - 1;
    s_utc_ms = deadline_utc_ms - 1;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(1, 80001));
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);

    ++s_elapsed_ms;
    ++s_utc_ms;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(1, 80001));
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, s_read_calls);
}

// 停止・待機・期限切れの古い通常記録で、新しい通常通知を止めない。
static void test_old_regular_records_wait_for_scheduled_event(void) {
    s_checkpoint_supported = true;
    for (int condition = 0; condition < 3; ++condition) {
        restart_with_saved_records(1900001);
        s_saved_present[0] = true;
        s_saved_checkpoints[0] = saved_wait(80001);

        if (condition == 0) {
            s_saved_checkpoints[0].state = NK_ALARM_STOPPED;
            s_saved_checkpoints[0].deadline_utc_ms = 0;
        } else if (condition == 2) {
            s_saved_checkpoints[0].state = NK_ALARM_RINGING;
            s_saved_checkpoints[0].used_count = 0;
        }

        TEST_ASSERT_EQUAL_INT(NK_ERROR_NOT_RUNNING, nk_android_alarm_runtime_on_launch(1, 80001));
        TEST_ASSERT_EQUAL_INT(0, s_stop_calls);
        TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);

        nk_alarm_settings settings = nk_alarm_settings_default();
        nk_android_alarm_runtime_configure(&settings);
        TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

        nk_android_alarm_snapshot snapshot;
        nk_android_alarm_runtime_snapshot(&snapshot);
        TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
        TEST_ASSERT_EQUAL_INT(0, snapshot.alarm.used_count);
    }
}

// スヌーズ通知を開き直しても、使用回数を初期化したり追加したりしない。
static void test_snooze_launch_preserves_saved_count(void) {
    s_checkpoint_supported = true;
    s_saved_present[0] = true;
    s_saved_checkpoints[0] = saved_wait(80001);
    restart_with_saved_records(1300000);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(1, 80002));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(1, 80002));

    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(1, snapshot.alarm.used_count);
    TEST_ASSERT_EQUAL_INT(1, s_read_calls);
    TEST_ASSERT_EQUAL_INT(0, s_write_calls);

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80002));
    TEST_ASSERT_EQUAL_INT(2, s_saved_checkpoints[0].used_count);
}

// 停止済みのスヌーズ通知から開いても、鳴動を開始し直さない。
static void test_closed_snooze_launch_only_mutes(void) {
    s_checkpoint_supported = true;
    s_saved_present[0] = true;
    s_saved_checkpoints[0] = saved_wait(80001);
    s_saved_checkpoints[0].state = NK_ALARM_STOPPED;
    s_saved_checkpoints[0].deadline_utc_ms = 0;

    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_on_launch(1, 80002));
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(80002, s_stopped_id);
    TEST_ASSERT_EQUAL_INT(0, s_schedule_calls);
}

// 保存記録がない通常通知は、予約到来の通知を待ち、勝手に開始しない。
static void test_regular_launch_without_record_waits(void) {
    s_checkpoint_supported = true;
    TEST_ASSERT_EQUAL_INT(NK_ERROR_NOT_RUNNING, nk_android_alarm_runtime_on_launch(1, 80001));
    nk_android_alarm_snapshot snapshot;
    nk_android_alarm_runtime_snapshot(&snapshot);
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, snapshot.alarm.state);
    TEST_ASSERT_EQUAL_INT(0, s_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_write_calls);
}

// 手動・自動モードの停止は一度だけ計測を終了し、新しい鳴動では再び終了できる。
static void test_manual_stop_finishes_once_per_alarm(void) {
    const int ids[] = {80001, 201, 80001};

    for (int i = 0; i < 3; ++i) {
        TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(ids[i], 0, s_elapsed_ms));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(ids[i]));
        TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(ids[i]));
        TEST_ASSERT_EQUAL_INT(i + 1, s_measurement_stop_calls);
        TEST_ASSERT_EQUAL_INT(i + 1, s_playback_stop_calls);
        TEST_ASSERT_EQUAL_INT(0, s_notice_calls);
        ++s_elapsed_ms;
    }
}

// スヌーズでは計測を続け、待機中の手動停止が成功した場合に終了する。
static void test_snooze_keeps_measurement_until_stop(void) {
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_snooze(80001));
    TEST_ASSERT_EQUAL_INT(0, s_measurement_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_playback_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_notice_calls);

    s_cancel_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));
    TEST_ASSERT_EQUAL_INT(0, s_measurement_stop_calls);

    s_cancel_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));
    TEST_ASSERT_EQUAL_INT(1, s_measurement_stop_calls);
    TEST_ASSERT_EQUAL_INT(1, s_playback_stop_calls);
}

// 鳴動停止が失敗した間は計測を続け、手動の再試行が成功した後で終了する。
static void test_manual_mute_failure_defers_wake(void) {
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    s_stop_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));
    TEST_ASSERT_EQUAL_INT(0, s_measurement_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_playback_stop_calls);

    s_stop_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));
    TEST_ASSERT_EQUAL_INT(1, s_measurement_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_notice_calls);
}

// 手動停止の失敗後に期限へ達しても、成功した停止は手動の意図を引き継ぐ。
static void test_timeout_retry_keeps_manual_stop_intent(void) {
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    s_stop_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80001));

    s_stop_result = NK_OK;
    s_elapsed_ms += NK_ALARM_RING_TIMEOUT_MS;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(1, s_measurement_stop_calls);
    TEST_ASSERT_EQUAL_INT(1, s_playback_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_notice_calls);
}

// 10分の境界と停止失敗時を確認し、自動停止の成功後だけ通知する。
static void test_automatic_stop_notifies_after_success(void) {
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(80001, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    s_elapsed_ms += NK_ALARM_RING_TIMEOUT_MS - 1;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(0, s_notice_calls);

    ++s_elapsed_ms;
    s_stop_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(0, s_notice_calls);

    s_stop_result = NK_OK;
    s_elapsed_ms += NK_ALARM_STOP_RETRY_MS;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(1, s_notice_calls);
    TEST_ASSERT_EQUAL_INT(0, s_measurement_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_playback_stop_calls);
}

// 通知失敗は1秒後に再試行し、計測や音声を終了しない。
static void test_notice_failure_retries_without_wake(void) {
    TEST_ASSERT_TRUE(nk_android_alarm_events_on_scheduled(201, 0, s_elapsed_ms));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());

    s_notice_result = NK_ERROR_IO;
    s_elapsed_ms += NK_ALARM_RING_TIMEOUT_MS;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(1, s_notice_calls);

    s_elapsed_ms += NK_ALARM_STOP_RETRY_MS - 1;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(1, s_notice_calls);

    ++s_elapsed_ms;
    s_notice_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_process());
    TEST_ASSERT_EQUAL_INT(2, s_notice_calls);
    TEST_ASSERT_EQUAL_INT(0, s_measurement_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_playback_stop_calls);
}

// 状態不明の停止失敗では計測を終了せず、成功後も同じ終了を重複させない。
static void test_cold_stop_finishes_only_after_success(void) {
    s_stop_result = NK_ERROR_IO;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));
    TEST_ASSERT_EQUAL_INT(0, s_measurement_stop_calls);

    s_stop_result = NK_OK;
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));
    TEST_ASSERT_EQUAL_INT(NK_OK, nk_android_alarm_runtime_stop(80002));
    TEST_ASSERT_EQUAL_INT(1, s_measurement_stop_calls);
    TEST_ASSERT_EQUAL_INT(1, s_playback_stop_calls);
    TEST_ASSERT_EQUAL_INT(0, s_notice_calls);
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
    RUN_TEST(test_saved_before_reservation);
    RUN_TEST(test_save_failure_leaves_ringing);
    RUN_TEST(test_storage_unavailable_keeps_process_control);
    RUN_TEST(test_booking_failure_keeps_prepared_checkpoint);
    RUN_TEST(test_mute_failure_keeps_prepared_checkpoint);
    RUN_TEST(test_cancel_failure_blocks_further_snooze);
    RUN_TEST(test_early_snooze_keeps_saved_count);
    RUN_TEST(test_automode_uses_base_storage_key);
    RUN_TEST(test_cold_snooze_loads_saved_count);
    RUN_TEST(test_saved_stop_blocks_late_ring);
    RUN_TEST(test_unusable_records_only_allow_stop);
    RUN_TEST(test_expired_disk_record_is_closed);
    RUN_TEST(test_stop_save_failure_retries_after_muting);
    RUN_TEST(test_failed_stop_blocks_snooze);
    RUN_TEST(test_old_stop_retry_does_not_overwrite_new_snooze);
    RUN_TEST(test_cold_stop_never_loads_old_state);
    RUN_TEST(test_disk_restore_keeps_manual_and_auto_separate);
    RUN_TEST(test_new_regular_does_not_load_old_record);
    RUN_TEST(test_cancel_failure_still_requests_mute);
    RUN_TEST(test_other_launch_reasons_do_nothing);
    RUN_TEST(test_repeated_launch_does_not_extend_timeout);
    RUN_TEST(test_regular_launch_restores_original_deadline);
    RUN_TEST(test_old_regular_records_wait_for_scheduled_event);
    RUN_TEST(test_snooze_launch_preserves_saved_count);
    RUN_TEST(test_closed_snooze_launch_only_mutes);
    RUN_TEST(test_regular_launch_without_record_waits);
    RUN_TEST(test_manual_stop_finishes_once_per_alarm);
    RUN_TEST(test_snooze_keeps_measurement_until_stop);
    RUN_TEST(test_manual_mute_failure_defers_wake);
    RUN_TEST(test_timeout_retry_keeps_manual_stop_intent);
    RUN_TEST(test_automatic_stop_notifies_after_success);
    RUN_TEST(test_notice_failure_retries_without_wake);
    RUN_TEST(test_cold_stop_finishes_only_after_success);

    return UNITY_END();
}
