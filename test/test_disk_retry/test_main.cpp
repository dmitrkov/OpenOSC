// The storage that failed at start (the NOR or its journal, before the mount; fork #23) is tried again
// once a minute while the device runs; once it answers, no more tries (a restart then mounts it).
#include "openosc/application/storage_retry.hpp"
#include <unity.h>

using openosc::StorageRetry;

void setUp() {}
void tearDown() {}

void test_nothing_failed_nothing_is_tried() {
    StorageRetry retry;
    TEST_ASSERT_FALSE(retry.due(0));
    TEST_ASSERT_FALSE(retry.due(10000000));
}

void test_a_failed_start_is_tried_again_a_minute_later_and_each_minute() {
    StorageRetry retry;
    retry.failed(5000);
    TEST_ASSERT_FALSE(retry.due(5000 + 59999));
    TEST_ASSERT_TRUE(retry.due(5000 + 60000));
    retry.tried(5000 + 60000);
    TEST_ASSERT_FALSE(retry.due(5000 + 119999));
    TEST_ASSERT_TRUE(retry.due(5000 + 120000));
}

void test_once_the_storage_answers_it_is_not_tried_again() {
    StorageRetry retry;
    retry.failed(0);
    retry.tried(60000);
    retry.recovered();
    TEST_ASSERT_FALSE(retry.due(10000000));
}

// The millisecond counter wraps after ~49.7 days of uptime.
void test_the_counter_wrapping_does_not_stop_the_tries() {
    StorageRetry retry;
    retry.failed(0xFFFFFFFFu - 1000);
    TEST_ASSERT_TRUE(retry.due(0xFFFFFFFFu - 1000 + 60000));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_nothing_failed_nothing_is_tried);
    RUN_TEST(test_a_failed_start_is_tried_again_a_minute_later_and_each_minute);
    RUN_TEST(test_once_the_storage_answers_it_is_not_tried_again);
    RUN_TEST(test_the_counter_wrapping_does_not_stop_the_tries);
    return UNITY_END();
}
