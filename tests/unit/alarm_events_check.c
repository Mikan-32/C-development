#include "alarm_events.h"
#include "unity.h"

#include <SDL3/SDL.h>
#include <stddef.h>

#define PRODUCER_EVENTS   12
#define CONCURRENT_EVENTS (PRODUCER_EVENTS * 2)

// 各テストの前に、受信箱を空にする。
void setUp(void);

// 各テストの後に、残っている通知を破棄する。
void tearDown(void);

// 各テストが独立した状態から始まるようにする。
void setUp(void) {
    nk_alarm_events_reset_for_test();
}

// 通知を次のテストへ持ち越さないようにする。
void tearDown(void) {
    nk_alarm_events_reset_for_test();
}

// 通知がコピーされ、登録した順番で取り出せることを確認する。
static void test_events_are_copied_and_received_in_order(void) {
    nk_alarm_event event = {.kind = NK_ALARM_EVENT_RING, .alarm_id = 80001, .elapsed_ms = 100};

    TEST_ASSERT_TRUE(nk_alarm_events_post(&event));

    event.kind = NK_ALARM_EVENT_STOP;
    event.alarm_id = 201;
    event.elapsed_ms = 200;

    TEST_ASSERT_TRUE(nk_alarm_events_post(&event));

    // 元の変数を書き換えても、保存済みの通知には影響しない。
    event.alarm_id = 99999;

    nk_alarm_event received = {0};

    TEST_ASSERT_TRUE(nk_alarm_events_take(&received));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_EVENT_RING, received.kind);
    TEST_ASSERT_EQUAL_INT(80001, received.alarm_id);
    TEST_ASSERT_EQUAL_INT64(100, received.elapsed_ms);

    TEST_ASSERT_TRUE(nk_alarm_events_take(&received));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_EVENT_STOP, received.kind);
    TEST_ASSERT_EQUAL_INT(201, received.alarm_id);
    TEST_ASSERT_EQUAL_INT64(200, received.elapsed_ms);

    TEST_ASSERT_FALSE(nk_alarm_events_take(&received));
}

// 空の受信箱では出力を変更せず、NULLへの取り出しでは通知を消費しない。
static void test_empty_and_null_output_preserve_data(void) {
    nk_alarm_event received = {.kind = NK_ALARM_EVENT_STOP, .alarm_id = 99, .elapsed_ms = 42};

    TEST_ASSERT_FALSE(nk_alarm_events_take(&received));
    TEST_ASSERT_EQUAL_INT(NK_ALARM_EVENT_STOP, received.kind);
    TEST_ASSERT_EQUAL_INT(99, received.alarm_id);
    TEST_ASSERT_EQUAL_INT64(42, received.elapsed_ms);

    nk_alarm_event event = {.kind = NK_ALARM_EVENT_SNOOZE, .alarm_id = 80001, .elapsed_ms = 300};

    TEST_ASSERT_TRUE(nk_alarm_events_post(&event));
    TEST_ASSERT_FALSE(nk_alarm_events_take(NULL));
    TEST_ASSERT_TRUE(nk_alarm_events_take(&received));
    TEST_ASSERT_EQUAL_INT(80001, received.alarm_id);
}

// 不正な種類・予約ID・時刻を受け付けないことを確認する。
static void test_invalid_events_are_rejected(void) {
    const nk_alarm_event invalid[] = {
        {(nk_alarm_event_kind)0, 1, 0},   {(nk_alarm_event_kind)4, 1, 0},
        {NK_ALARM_EVENT_RING, 0, 0},      {NK_ALARM_EVENT_RING, -1, 0},
        {NK_ALARM_EVENT_RING, 100000, 0}, {NK_ALARM_EVENT_RING, 1, -1}};

    TEST_ASSERT_FALSE(nk_alarm_events_post(NULL));

    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
        TEST_ASSERT_FALSE(nk_alarm_events_post(&invalid[i]));
    }

    nk_alarm_event received = {0};
    TEST_ASSERT_FALSE(nk_alarm_events_take(&received));
}

// 満杯でも古い通知を上書きせず、空にした後は再び登録できることを確認する。
static void test_full_queue_preserves_events_and_can_be_reused(void) {
    for (unsigned int i = 0; i < NK_ALARM_EVENT_CAPACITY; i++) {
        nk_alarm_event event = {
            .kind = NK_ALARM_EVENT_RING, .alarm_id = (int)i + 1, .elapsed_ms = i};

        TEST_ASSERT_TRUE(nk_alarm_events_post(&event));
    }

    nk_alarm_event extra = {.kind = NK_ALARM_EVENT_STOP, .alarm_id = 90000, .elapsed_ms = 500};

    TEST_ASSERT_FALSE(nk_alarm_events_post(&extra));

    nk_alarm_event received = {0};

    for (unsigned int i = 0; i < NK_ALARM_EVENT_CAPACITY; i++) {
        TEST_ASSERT_TRUE(nk_alarm_events_take(&received));
        TEST_ASSERT_EQUAL_INT((int)i + 1, received.alarm_id);
    }

    TEST_ASSERT_FALSE(nk_alarm_events_take(&received));
    TEST_ASSERT_TRUE(nk_alarm_events_post(&extra));
    TEST_ASSERT_TRUE(nk_alarm_events_take(&received));
    TEST_ASSERT_EQUAL_INT(90000, received.alarm_id);
}

// 別スレッドから、重複しない予約IDの通知を順番に登録する。
static int post_from_thread(void *userdata) {
    int first_id = *(int *)userdata;

    for (int i = 0; i < PRODUCER_EVENTS; i++) {
        nk_alarm_event event = {
            .kind = NK_ALARM_EVENT_RING, .alarm_id = first_id + i, .elapsed_ms = i};

        if (!nk_alarm_events_post(&event)) {
            return 1;
        }

        SDL_Delay(0);
    }

    return 0;
}

// 2つのスレッドが登録しても、通知の欠落・重複・順序の逆転がないことを確認する。
static void test_two_threads_can_post_without_losing_events(void) {
    int first_ids[2] = {1, PRODUCER_EVENTS + 1};
    SDL_Thread *threads[2];
    bool created[2];
    int results[2] = {-1, -1};

    for (int i = 0; i < 2; i++) {
        threads[i] = SDL_CreateThread(post_from_thread, "alarm-events", &first_ids[i]);
        created[i] = threads[i] != NULL;
    }

    // 検証を始める前に、作成できたスレッドをすべて終了待ちする。
    for (int i = 0; i < 2; i++) {
        if (created[i]) {
            SDL_WaitThread(threads[i], &results[i]);
        }
    }

    TEST_ASSERT_TRUE(created[0]);
    TEST_ASSERT_TRUE(created[1]);
    TEST_ASSERT_EQUAL_INT(0, results[0]);
    TEST_ASSERT_EQUAL_INT(0, results[1]);

    bool seen[CONCURRENT_EVENTS] = {0};
    int next_ids[2] = {1, PRODUCER_EVENTS + 1};
    nk_alarm_event received = {0};

    for (int i = 0; i < CONCURRENT_EVENTS; i++) {
        TEST_ASSERT_TRUE(nk_alarm_events_take(&received));
        TEST_ASSERT_TRUE(received.alarm_id >= 1 && received.alarm_id <= CONCURRENT_EVENTS);

        TEST_ASSERT_FALSE(seen[received.alarm_id - 1]);
        seen[received.alarm_id - 1] = true;

        int producer = received.alarm_id <= PRODUCER_EVENTS ? 0 : 1;

        TEST_ASSERT_EQUAL_INT(next_ids[producer], received.alarm_id);
        next_ids[producer]++;

        TEST_ASSERT_EQUAL_INT64((received.alarm_id - 1) % PRODUCER_EVENTS, received.elapsed_ms);
    }

    TEST_ASSERT_FALSE(nk_alarm_events_take(&received));
}

// SDLのスレッド機能を用意し、受信箱のテストを実行する。
int main(void) {
    if (!SDL_Init(SDL_INIT_EVENTS)) {
        return 1;
    }

    UNITY_BEGIN();
    RUN_TEST(test_events_are_copied_and_received_in_order);
    RUN_TEST(test_empty_and_null_output_preserve_data);
    RUN_TEST(test_invalid_events_are_rejected);
    RUN_TEST(test_full_queue_preserves_events_and_can_be_reused);
    RUN_TEST(test_two_threads_can_post_without_losing_events);
    int failures = UNITY_END();

    SDL_Quit();
    return failures;
}
