#include "alarm_settings.h"
#include "unity.h"

void setUp(void);
void tearDown(void);

void setUp(void) {
}

void tearDown(void) {
}

/* 平日・休日とスヌーズの初期値が仕様どおりであることを確認する。 */
static void test_defaults(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    TEST_ASSERT_TRUE(nk_alarm_settings_valid(&settings));
    TEST_ASSERT_TRUE(settings.weekday.enabled);
    TEST_ASSERT_FALSE(settings.weekend.enabled);
    TEST_ASSERT_EQUAL_INT(6, settings.weekday.hour);
    TEST_ASSERT_EQUAL_INT(30, settings.weekday.minute);
    TEST_ASSERT_EQUAL_INT(6, settings.weekend.hour);
    TEST_ASSERT_EQUAL_INT(30, settings.weekend.minute);
    TEST_ASSERT_EQUAL_INT(5, settings.snooze_min);
    TEST_ASSERT_EQUAL_INT(3, settings.max_count);
}

/* 0:00・23:59と、選択可能なスヌーズの長さ・回数を組み合わせて確認する。 */
static void test_valid_boundaries(void) {
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.weekday.hour = 0;
    settings.weekday.minute = 0;
    settings.weekend.hour = 23;
    settings.weekend.minute = 59;
    for (int minutes = 5; minutes <= 15; minutes += 5) {
        settings.snooze_min = minutes;
        for (int count = 0; count <= 5; ++count) {
            settings.max_count = count;
            TEST_ASSERT_TRUE(nk_alarm_settings_valid(&settings));
        }
    }
}

/* オフにした日も含めて、不正な時・分を拒否することを確認する。 */
static void test_invalid_times(void) {
    static const int hours[] = {-1, 24};
    static const int minutes[] = {-1, 60};
    for (unsigned int day = 0; day < 2; ++day) {
        for (unsigned int i = 0; i < 2; ++i) {
            nk_alarm_settings settings = nk_alarm_settings_default();
            nk_alarm_day_setting *target = day == 0 ? &settings.weekday : &settings.weekend;
            target->hour = hours[i];
            TEST_ASSERT_FALSE(nk_alarm_settings_valid(&settings));
            target->hour = 6;
            target->minute = minutes[i];
            TEST_ASSERT_FALSE(nk_alarm_settings_valid(&settings));
        }
    }
}

/* 選択肢以外のスヌーズ時間、範囲外の回数、NULLを拒否する。 */
static void test_invalid_snooze_settings(void) {
    TEST_ASSERT_FALSE(nk_alarm_settings_valid(NULL));
    static const int minutes[] = {-5, 0, 1, 6, 20};
    for (unsigned int i = 0; i < sizeof(minutes) / sizeof(minutes[0]); ++i) {
        nk_alarm_settings settings = nk_alarm_settings_default();
        settings.snooze_min = minutes[i];
        TEST_ASSERT_FALSE(nk_alarm_settings_valid(&settings));
    }
    nk_alarm_settings settings = nk_alarm_settings_default();
    settings.max_count = -1;
    TEST_ASSERT_FALSE(nk_alarm_settings_valid(&settings));
    settings.max_count = 6;
    TEST_ASSERT_FALSE(nk_alarm_settings_valid(&settings));
}

/* アラーム設定の初期値と、許可する値の境界を確認する。 */
int main(void) {
    UNITY_BEGIN();
    RUN_TEST(test_defaults);
    RUN_TEST(test_valid_boundaries);
    RUN_TEST(test_invalid_times);
    RUN_TEST(test_invalid_snooze_settings);
    return UNITY_END();
}
