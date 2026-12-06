// When the running device saves its settings and theme (fork #18; fork #26: fewer NOR erases while one
// is adjusting): two minutes after the last change, five after the first at the latest, at once when
// Settings closes, ten minutes on after a failed save. Values: the developer's decision (2026-12-06).
#include "openosc/application/save_timing.hpp"
#include <unity.h>

using openosc::SaveTiming;

void setUp() {}
void tearDown() {}

void test_nothing_changed_is_never_due() {
    SaveTiming timing;
    TEST_ASSERT_FALSE(timing.due(0));
    TEST_ASSERT_FALSE(timing.due(10000000));
}

void test_one_change_is_due_two_minutes_later() {
    SaveTiming timing;
    timing.changed(1000);
    TEST_ASSERT_FALSE(timing.due(1000 + 119999));
    TEST_ASSERT_TRUE(timing.due(1000 + 120000));
}

void test_each_change_restarts_the_quiet_time() {
    SaveTiming timing;
    timing.changed(0);
    timing.changed(100000);
    TEST_ASSERT_FALSE(timing.due(200000)); // 100 s after the last change.
    TEST_ASSERT_TRUE(timing.due(220000));
}

void test_changes_that_keep_coming_are_saved_five_minutes_after_the_first() {
    SaveTiming timing;
    uint32_t now = 5000;
    for (; now < 5000 + 300000; now += 30000) {
        timing.changed(now);
        TEST_ASSERT_FALSE(timing.due(now));
    }
    TEST_ASSERT_TRUE(timing.due(5000 + 300000));
}

void test_closing_settings_makes_the_save_due_at_once() {
    SaveTiming timing;
    timing.changed(0);
    timing.closed();
    TEST_ASSERT_TRUE(timing.due(1));
}

void test_closing_settings_without_changes_saves_nothing() {
    SaveTiming timing;
    timing.closed();
    TEST_ASSERT_FALSE(timing.due(1));
}

void test_a_failed_save_is_tried_again_ten_minutes_on_or_when_settings_closes() {
    SaveTiming timing;
    timing.changed(0);
    TEST_ASSERT_TRUE(timing.due(120000));
    timing.saved(false, 120000);
    timing.changed(130000);
    TEST_ASSERT_FALSE(timing.due(120000 + 599999));
    TEST_ASSERT_TRUE(timing.due(120000 + 600000));
    timing.saved(false, 720000);
    timing.closed();
    TEST_ASSERT_TRUE(timing.due(720001));
}

void test_a_saved_change_waits_for_the_next_one() {
    SaveTiming timing;
    timing.changed(0);
    timing.saved(true, 120000);
    TEST_ASSERT_FALSE(timing.waiting());
    TEST_ASSERT_FALSE(timing.due(1000000));
    timing.changed(1000000);
    TEST_ASSERT_TRUE(timing.due(1000000 + 120000));
}

// The millisecond counter wraps after ~49.7 days of uptime.
void test_the_counter_wrapping_does_not_hold_the_save() {
    SaveTiming timing;
    const uint32_t start = 0xFFFFFFFFu - 60000;
    timing.changed(start);
    TEST_ASSERT_FALSE(timing.due(start + 100000));
    TEST_ASSERT_TRUE(timing.due(start + 120000));
}

// A save held back for weeks (a DMM log the whole time): due as soon as it may run, not 24.8 days later.
void test_a_save_held_back_for_weeks_is_still_due() {
    SaveTiming timing;
    timing.changed(1000);
    TEST_ASSERT_TRUE(timing.due(1000 + 30u * 24 * 3600 * 1000));
    timing.saved(false, 2000);
    TEST_ASSERT_TRUE(timing.due(2000 + 30u * 24 * 3600 * 1000));
}

// A change stamped a few milliseconds after the pass's `now` (a handler that reads the clock itself,
// remote/backend.cpp): not 49 days ago, so not due at once.
void test_a_change_stamped_after_now_is_not_due_at_once() {
    SaveTiming timing;
    timing.changed(1000005);
    TEST_ASSERT_FALSE(timing.due(1000000));
    TEST_ASSERT_FALSE(timing.due(1000005 + 119999));
    TEST_ASSERT_TRUE(timing.due(1000005 + 120000));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_change_stamped_after_now_is_not_due_at_once);
    RUN_TEST(test_a_save_held_back_for_weeks_is_still_due);
    RUN_TEST(test_nothing_changed_is_never_due);
    RUN_TEST(test_one_change_is_due_two_minutes_later);
    RUN_TEST(test_each_change_restarts_the_quiet_time);
    RUN_TEST(test_changes_that_keep_coming_are_saved_five_minutes_after_the_first);
    RUN_TEST(test_closing_settings_makes_the_save_due_at_once);
    RUN_TEST(test_closing_settings_without_changes_saves_nothing);
    RUN_TEST(test_a_failed_save_is_tried_again_ten_minutes_on_or_when_settings_closes);
    RUN_TEST(test_a_saved_change_waits_for_the_next_one);
    RUN_TEST(test_the_counter_wrapping_does_not_hold_the_save);
    return UNITY_END();
}
