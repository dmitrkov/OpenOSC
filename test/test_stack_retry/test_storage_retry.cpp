// The storage's start tried again while the device runs (fork #23) on the whole stack
// (test/support/nor_stack.hpp): the same step the application runs once a minute (retryStorageStart),
// not a copy of it. A NOR that did not answer is started again until it does; a journal that fails runs
// JournalTries times at most, the start's included; once the storage answers, the volume is still not
// mounted (a restart mounts it with the start's whole check).
#include "nor_stack.hpp"
#include "openosc/application/storage_retry.hpp"
#include "openosc/storage/block_journal.hpp"
#include <unity.h>

using openosc::StorageRetry;

namespace {
constexpr uint32_t Minute = StorageRetry::IntervalMs;
// FORMAT cut after its marker: the journal refuses the volume ("FORMAT INTERRUPTED").
void interruptedFormat() {
    openosc::NorFlash nor;
    TEST_ASSERT_TRUE(nor.initialize());
    openosc::BlockJournal journal(nor);
    TEST_ASSERT_TRUE(journal.prepareFormat());
}
} // namespace

void setUp() { test::format(); }
void tearDown() { test::nor.silent = false; }

void test_a_nor_that_answers_later_brings_the_storage_back() {
    test::nor.silent = true;
    test::Stack stack; // The start: no NOR.
    TEST_ASSERT_FALSE(stack.norReady);
    StorageRetry retry;
    retry.failed(0, stack.norReady);
    TEST_ASSERT_FALSE(retry.due(Minute - 1));
    openosc::retryStorageStart(retry, stack.nor, stack.disk, Minute); // Still silent.
    TEST_ASSERT_FALSE(retry.back());
    TEST_ASSERT_FALSE(retry.norStarted());
    TEST_ASSERT_FALSE(retry.due(Minute + Minute - 1)); // A minute from this try.
    test::nor.silent = false;
    TEST_ASSERT_TRUE(retry.due(2 * Minute));
    openosc::retryStorageStart(retry, stack.nor, stack.disk, 2 * Minute);
    TEST_ASSERT_TRUE(retry.norStarted());
    TEST_ASSERT_TRUE(retry.back());
    TEST_ASSERT_TRUE(stack.disk.journaled());
    TEST_ASSERT_FALSE(stack.fs.mounted()); // Only a restart mounts it.
    TEST_ASSERT_FALSE(retry.due(10 * Minute));
}

void test_a_failing_journal_is_tried_three_times_with_the_start() {
    interruptedFormat();
    test::Stack stack;
    TEST_ASSERT_TRUE(stack.norReady);
    TEST_ASSERT_FALSE(stack.diskReady);
    StorageRetry retry;
    retry.failed(0, stack.norReady); // The start's try.
    for (unsigned n = 1; n < StorageRetry::JournalTries; ++n) {
        TEST_ASSERT_TRUE(retry.due(n * Minute));
        openosc::retryStorageStart(retry, stack.nor, stack.disk, n * Minute);
        TEST_ASSERT_FALSE(retry.back());
        TEST_ASSERT_EQUAL_STRING("FORMAT INTERRUPTED. FORMAT DISK AGAIN", stack.disk.error());
    }
    TEST_ASSERT_FALSE(retry.due(10 * Minute)); // Three tries: no more.
}

// The NOR answered at last, its journal refused the volume: the journal's tries from then on.
void test_a_nor_back_with_a_failing_journal_stops_after_its_tries() {
    interruptedFormat();
    test::nor.silent = true;
    test::Stack stack;
    StorageRetry retry;
    retry.failed(0, stack.norReady);
    test::nor.silent = false;
    unsigned tries = 0;
    for (uint32_t at = Minute; retry.due(at) && tries < 10; at += Minute, ++tries)
        openosc::retryStorageStart(retry, stack.nor, stack.disk, at);
    TEST_ASSERT_TRUE(retry.norStarted());
    TEST_ASSERT_FALSE(retry.back());
    TEST_ASSERT_EQUAL_UINT(StorageRetry::JournalTries, tries);
}

// A call before the minute (or after the last try) starts nothing: the bound holds for any caller.
void test_a_call_that_is_not_due_tries_nothing() {
    test::nor.silent = true;
    test::Stack stack;
    StorageRetry retry;
    retry.failed(0, stack.norReady);
    test::nor.silent = false;
    openosc::retryStorageStart(retry, stack.nor, stack.disk, Minute - 1);
    TEST_ASSERT_FALSE(retry.norStarted());
    TEST_ASSERT_TRUE(retry.due(Minute)); // Its minute still counts from the start.
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_a_call_that_is_not_due_tries_nothing);
    RUN_TEST(test_a_nor_that_answers_later_brings_the_storage_back);
    RUN_TEST(test_a_failing_journal_is_tried_three_times_with_the_start);
    RUN_TEST(test_a_nor_back_with_a_failing_journal_stops_after_its_tries);
    return UNITY_END();
}
