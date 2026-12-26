#include "alarm_control.h"
#include "unity.h"

#include <stddef.h>
#include <stdint.h>

#define TEST_UTC_MS INT64_C(1704067200000)

void setUp(void) {
}

void tearDown(void) {
}

// 正常なスヌーズ待ちの保存値を作る。
static nk_alarm_checkpoint waiting_checkpoint(void) {
    return (nk_alarm_checkpoint){.version = NK_ALARM_CHECKPOINT_VERSION,
                                 .alarm_id = 80001,
                                 .state = NK_ALARM_SNOOZED,
                                 .used_count = 1,
                                 .max_count = 3,
                                 .snooze_min = 5,
                                 .deadline_utc_ms = TEST_UTC_MS + INT64_C(300000),
                                 .saved_utc_ms = TEST_UTC_MS};
}

// 8項目の順序と、32ビットに収まらないUTC時刻を確認する。
static void test_encode_has_fixed_field_order(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {0};
    const int64_t expected[NK_ALARM_CHECKPOINT_FIELDS] = {
        NK_ALARM_CHECKPOINT_VERSION,   80001,      NK_ALARM_SNOOZED, 1, 3, 5,
        TEST_UTC_MS + INT64_C(300000), TEST_UTC_MS};

    TEST_ASSERT_TRUE(nk_alarm_checkpoint_encode(&checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS));
    TEST_ASSERT_EQUAL_INT64_ARRAY(expected, values, NK_ALARM_CHECKPOINT_FIELDS);
}

// 待機中の設定・使用回数・期限が往復変換で変わらないことを確認する。
static void test_waiting_checkpoint_round_trip(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    nk_alarm_checkpoint restored = {0};
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {0};
    int64_t restored_values[NK_ALARM_CHECKPOINT_FIELDS] = {0};

    TEST_ASSERT_TRUE(nk_alarm_checkpoint_encode(&checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS));
    TEST_ASSERT_TRUE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    TEST_ASSERT_TRUE(
        nk_alarm_checkpoint_encode(&restored, restored_values, NK_ALARM_CHECKPOINT_FIELDS));
    TEST_ASSERT_EQUAL_INT64_ARRAY(values, restored_values, NK_ALARM_CHECKPOINT_FIELDS);
}

// 鳴動中と停止済みの保存値も読み戻せることを確認する。
static void test_ringing_and_stopped_checkpoints(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    nk_alarm_checkpoint restored = {0};
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {0};

    checkpoint.state = NK_ALARM_RINGING;
    TEST_ASSERT_TRUE(nk_alarm_checkpoint_encode(&checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS));
    TEST_ASSERT_TRUE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_RINGING, restored.state);

    checkpoint.state = NK_ALARM_STOPPED;
    checkpoint.deadline_utc_ms = 0;
    TEST_ASSERT_TRUE(nk_alarm_checkpoint_encode(&checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS));
    TEST_ASSERT_TRUE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_STOPPED, restored.state);
    TEST_ASSERT_EQUAL_INT64(0, restored.deadline_utc_ms);
}

// 配列の長さが8以外なら拒否し、変換先を変更しないことを確認する。
static void test_rejects_wrong_field_count(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    nk_alarm_checkpoint restored = {.alarm_id = 77};
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {9};

    TEST_ASSERT_FALSE(nk_alarm_checkpoint_encode(&checkpoint, values, 7));
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_encode(&checkpoint, values, 9));
    TEST_ASSERT_EQUAL_INT64(9, values[0]);
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(values, 7, &restored));
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(values, 9, &restored));
    TEST_ASSERT_EQUAL_INT(77, restored.alarm_id);
}

// intの項目に大きな値が混じっても、変換してから判定することを防ぐ。
static void test_rejects_integer_overflow(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    const int64_t outside_int = INT64_C(4294967297);

    for (size_t i = 0; i < 6; ++i) {
        nk_alarm_checkpoint restored = {.alarm_id = 77};
        int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {0};
        TEST_ASSERT_TRUE(
            nk_alarm_checkpoint_encode(&checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS));
        values[i] = outside_int;
        TEST_ASSERT_FALSE(
            nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
        TEST_ASSERT_EQUAL_INT(77, restored.alarm_id);
        values[i] = INT64_MIN;
        TEST_ASSERT_FALSE(
            nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    }
}

// 配列の長さが正しくても、形式や設定が不正なら拒否する。
static void test_rejects_invalid_field_values(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    const int64_t invalid[6] = {99, 0, 99, -1, 6, 7};

    for (size_t i = 0; i < 6; ++i) {
        nk_alarm_checkpoint restored = {.alarm_id = 77};
        int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {0};
        TEST_ASSERT_TRUE(
            nk_alarm_checkpoint_encode(&checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS));
        values[i] = invalid[i];
        TEST_ASSERT_FALSE(
            nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
        TEST_ASSERT_EQUAL_INT(77, restored.alarm_id);
    }
}

// 回数の大小関係と、状態に対応しない期限を拒否する。
static void test_rejects_inconsistent_state(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    nk_alarm_checkpoint restored = {.alarm_id = 77};
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {0};
    TEST_ASSERT_TRUE(nk_alarm_checkpoint_encode(&checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS));

    values[3] = 4;
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    values[3] = 0;
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    values[3] = 1;
    values[6] += 1;
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    values[2] = NK_ALARM_STOPPED;
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    values[6] = 0;
    values[7] = -1;
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &restored));
    TEST_ASSERT_EQUAL_INT(77, restored.alarm_id);
}

// 不正な構造体を書き出そうとしても、出力配列を途中まで変更しない。
static void test_invalid_encode_preserves_output(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {9, 8, 7, 6, 5, 4, 3, 2};
    const int64_t expected[NK_ALARM_CHECKPOINT_FIELDS] = {9, 8, 7, 6, 5, 4, 3, 2};

    checkpoint.used_count = 4;
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_encode(&checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS));
    TEST_ASSERT_EQUAL_INT64_ARRAY(expected, values, NK_ALARM_CHECKPOINT_FIELDS);
}

// 入力や出力がNULLでも、読み書きせず失敗を返す。
static void test_rejects_null_arguments(void) {
    nk_alarm_checkpoint checkpoint = waiting_checkpoint();
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS] = {0};

    TEST_ASSERT_FALSE(nk_alarm_checkpoint_encode(NULL, values, NK_ALARM_CHECKPOINT_FIELDS));
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_encode(&checkpoint, NULL, NK_ALARM_CHECKPOINT_FIELDS));
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(NULL, NK_ALARM_CHECKPOINT_FIELDS, &checkpoint));
    TEST_ASSERT_FALSE(nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, NULL));
}

// 保存形式の互換性と、不正データの拒否をまとめて実行する。
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_encode_has_fixed_field_order);
    RUN_TEST(test_waiting_checkpoint_round_trip);
    RUN_TEST(test_ringing_and_stopped_checkpoints);
    RUN_TEST(test_rejects_wrong_field_count);
    RUN_TEST(test_rejects_integer_overflow);
    RUN_TEST(test_rejects_invalid_field_values);
    RUN_TEST(test_rejects_inconsistent_state);
    RUN_TEST(test_invalid_encode_preserves_output);
    RUN_TEST(test_rejects_null_arguments);
    return UNITY_END();
}
