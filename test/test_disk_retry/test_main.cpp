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
    TEST_ASSERT_FALSE(retry.noticeDue());
}

void test_a_failed_start_is_tried_again_a_minute_later_and_each_minute() {
    StorageRetry retry;
    retry.failed(5000, false);
    TEST_ASSERT_FALSE(retry.due(5000 + 59999));
    TEST_ASSERT_TRUE(retry.due(5000 + 60000));
    retry.tried(5000 + 60000);
    TEST_ASSERT_FALSE(retry.due(5000 + 119999));
    TEST_ASSERT_TRUE(retry.due(5000 + 120000));
}

void test_once_the_storage_answers_it_is_not_tried_again() {
    StorageRetry retry;
    retry.failed(0, false);
    retry.tried(60000);
    retry.recovered();
    TEST_ASSERT_FALSE(retry.due(10000000));
}

// The millisecond counter wraps after ~49.7 days of uptime.
void test_the_counter_wrapping_does_not_stop_the_tries() {
    StorageRetry retry;
    retry.failed(0xFFFFFFFFu - 1000, false);
    TEST_ASSERT_TRUE(retry.due(0xFFFFFFFFu - 1000 + 60000));
}

// A NOR whose start failed part-way can have its size set already (the SFDP probe runs before the
// 4-byte address mode): only a finished start counts, and only that one is not run again.
void test_the_nor_is_started_again_until_a_start_finishes() {
    StorageRetry retry;
    retry.failed(0, false);
    TEST_ASSERT_FALSE(retry.norStarted());
    retry.tried(60000);
    TEST_ASSERT_FALSE(retry.norStarted());
    retry.norAnswered();
    TEST_ASSERT_TRUE(retry.norStarted());
    StorageRetry journal;
    journal.failed(0, true); // The NOR started; its journal did not.
    TEST_ASSERT_TRUE(journal.norStarted());
}

// A journal that fails can have erased and programmed on the way (a replay of a cut write): it is not
// run again each minute for the rest of the session, three times at most with the start's.
void test_a_failing_journal_is_tried_three_times_with_the_start() {
    StorageRetry retry;
    retry.failed(0, true); // 1: the start's.
    retry.tried(60000);
    retry.journalFailed(); // 2
    TEST_ASSERT_TRUE(retry.due(120000));
    retry.tried(120000);
    retry.journalFailed(); // 3
    TEST_ASSERT_FALSE(retry.due(180000));
    TEST_ASSERT_FALSE(retry.due(10000000));
}

// A NOR that does not answer writes nothing: its tries do not count against the journal's.
void test_a_silent_nor_is_tried_for_as_long_as_the_device_runs() {
    StorageRetry retry;
    retry.failed(0, false);
    for (uint32_t minute = 1; minute <= 100; ++minute) {
        TEST_ASSERT_TRUE(retry.due(minute * 60000));
        retry.tried(minute * 60000);
    }
    retry.norAnswered();
    retry.journalFailed();
    retry.journalFailed();
    TEST_ASSERT_TRUE(retry.due(101 * 60000));
    retry.journalFailed();
    TEST_ASSERT_FALSE(retry.due(102 * 60000));
}

// The restart notice waits until it can be shown (UI up, no other notice) and is shown once; the
// storage stays back for the session's save notices.
void test_the_restart_notice_waits_until_it_is_shown() {
    StorageRetry retry;
    retry.failed(0, false);
    TEST_ASSERT_FALSE(retry.back());
    TEST_ASSERT_FALSE(retry.noticeDue());
    retry.recovered();
    TEST_ASSERT_TRUE(retry.back());
    TEST_ASSERT_TRUE(retry.noticeDue());
    TEST_ASSERT_TRUE(retry.noticeDue()); // Not shown yet: still due.
    retry.noticed();
    TEST_ASSERT_FALSE(retry.noticeDue());
    TEST_ASSERT_TRUE(retry.back());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_nothing_failed_nothing_is_tried);
    RUN_TEST(test_a_failed_start_is_tried_again_a_minute_later_and_each_minute);
    RUN_TEST(test_once_the_storage_answers_it_is_not_tried_again);
    RUN_TEST(test_the_counter_wrapping_does_not_stop_the_tries);
    RUN_TEST(test_the_nor_is_started_again_until_a_start_finishes);
    RUN_TEST(test_a_failing_journal_is_tried_three_times_with_the_start);
    RUN_TEST(test_a_silent_nor_is_tried_for_as_long_as_the_device_runs);
    RUN_TEST(test_the_restart_notice_waits_until_it_is_shown);
    return UNITY_END();
}
