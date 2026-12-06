// The NOR erase counter (fork #27): it counts the driver's erases per block, keeps them across starts
// (copy + log), folds the log into a new copy, and a cut at any step of a fold or a log write loses
// nothing it had written and counts nothing twice. The chip: test/support/ram_nor.hpp.
#include "ram_disk.hpp" // FatFs's disk functions, which the env links.
#include "ram_nor.hpp"
#include "openosc/storage/nor_wear.hpp"
#include <unity.h>

using openosc::NorFlash;
using openosc::NorWear;

namespace {
constexpr uint32_t Block = NorWear::BlockBytes;
alignas(4) uint8_t scratch[Block];
NorFlash flash;

// A counter on the chip as it is, the driver's hook its own.
struct Counter {
    NorWear wear{flash};
    Counter() {
        flash.initialize();
        openosc::norWear = &wear;
    }
    ~Counter() { openosc::norWear = nullptr; }
    NorWear::Summary summary() {
        NorWear::Summary s;
        TEST_ASSERT_TRUE(wear.summary(scratch, s));
        return s;
    }
};
void erase(uint32_t block, unsigned times) {
    for (unsigned i = 0; i < times; ++i) TEST_ASSERT_TRUE(flash.eraseSector(block * Block));
}
} // namespace

void setUp() { test::nor = {}; }
void tearDown() { openosc::norWear = nullptr; }

void test_the_driver_s_erases_are_counted_per_block() {
    Counter c;
    TEST_ASSERT_TRUE(c.wear.open());
    erase(5, 3);
    erase(7, 1);
    const auto s = c.summary();
    TEST_ASSERT_EQUAL(4, s.total);
    TEST_ASSERT_EQUAL(3, s.maxErases);
    TEST_ASSERT_EQUAL(5, s.block);
    TEST_ASSERT_EQUAL(0, s.errors);
}

void test_the_counts_survive_a_restart_once_flushed() {
    {
        Counter c;
        TEST_ASSERT_TRUE(c.wear.open());
        erase(9, 300); // Over two pages of the log.
        TEST_ASSERT_TRUE(c.wear.flush());
    }
    Counter c;
    TEST_ASSERT_TRUE(c.wear.open());
    const auto s = c.summary();
    TEST_ASSERT_EQUAL(300, s.total);
    TEST_ASSERT_EQUAL(300, s.maxErases);
    TEST_ASSERT_EQUAL(9, s.block);
}

// The counter's own erases (its log, its copies) are not counted.
void test_a_fold_keeps_the_counts_and_adds_none_of_its_own() {
    Counter c;
    TEST_ASSERT_TRUE(c.wear.open());
    for (uint32_t i = 0; i < 3 * NorWear::LogEntries / 4 + 10; ++i) erase(1 + i % 50, 1);
    TEST_ASSERT_TRUE(c.wear.flush());
    TEST_ASSERT_TRUE(c.wear.due());
    const auto before = c.summary();
    TEST_ASSERT_TRUE(c.wear.fold(scratch));
    TEST_ASSERT_FALSE(c.wear.due());
    const auto after = c.summary();
    TEST_ASSERT_EQUAL(before.total, after.total);
    TEST_ASSERT_EQUAL(before.maxErases, after.maxErases);
    TEST_ASSERT_EQUAL(before.block, after.block);
    Counter again;
    TEST_ASSERT_TRUE(again.wear.open());
    TEST_ASSERT_EQUAL(before.total, again.summary().total);
}

// A cut at every step of a fold, stopped outright or half done: the next start has every erase once.
void test_a_cut_during_a_fold_loses_nothing_and_counts_nothing_twice() {
    for (int torn = 0; torn < 2; ++torn) {
        for (int cut = 0; cut < 40; ++cut) {
            test::nor = {};
            {
                Counter c;
                TEST_ASSERT_TRUE(c.wear.open());
                erase(3, 500);
                erase(4, 200);
                TEST_ASSERT_TRUE(c.wear.flush());
                test::nor.operationsLeft = cut;
                test::nor.torn = torn;
                c.wear.fold(scratch);
                test::nor.restore();
                test::nor.torn = false;
            }
            Counter c;
            TEST_ASSERT_TRUE(c.wear.open());
            const auto s = c.summary();
            TEST_ASSERT_EQUAL(700, s.total);
            TEST_ASSERT_EQUAL(500, s.maxErases);
            TEST_ASSERT_EQUAL(3, s.block);
        }
    }
}

// A cut while a page of the log is written: that page's entries are there or not, never half counted.
void test_a_cut_during_a_log_write_keeps_the_earlier_pages() {
    for (int torn = 0; torn < 2; ++torn) {
        for (int cut = 0; cut < 4; ++cut) {
            test::nor = {};
            {
                Counter c;
                TEST_ASSERT_TRUE(c.wear.open());
                erase(2, NorWear::Entries * 3); // Three whole pages.
                TEST_ASSERT_TRUE(c.wear.flush());
                erase(6, 100); // Past the half a torn program leaves.
                test::nor.operationsLeft = cut;
                test::nor.torn = torn;
                c.wear.flush();
                test::nor.restore();
                test::nor.torn = false;
            }
            Counter c;
            TEST_ASSERT_TRUE(c.wear.open());
            const auto s = c.summary();
            TEST_ASSERT_TRUE_MESSAGE(s.total == NorWear::Entries * 3 || s.total == NorWear::Entries * 3 + 100, "half a page counted");
            TEST_ASSERT_EQUAL(NorWear::Entries * 3, s.maxErases);
        }
    }
}

// The log full and no fold: further erases are dropped and counted as lost, the log keeps the rest.
void test_a_full_log_counts_what_it_drops() {
    Counter c;
    TEST_ASSERT_TRUE(c.wear.open());
    erase(8, NorWear::LogEntries + 3 * NorWear::Entries);
    const auto s = c.summary();
    TEST_ASSERT_GREATER_OR_EQUAL(NorWear::LogEntries, s.total);
    TEST_ASSERT_GREATER_THAN(0, s.lost);
    TEST_ASSERT_EQUAL(NorWear::LogEntries + 3 * NorWear::Entries, s.total + s.lost);
}

// A failed verify (a program or erase that did not take) is the sign of wear; an erase the bus or a time
// out stopped is not (a glitch must not warn for good): it counts as an erase only.
void test_only_a_failed_verify_counts_as_an_error() {
    Counter c;
    TEST_ASSERT_TRUE(c.wear.open());
    c.wear.erased(11 * Block, 0, false);
    c.wear.failed();
    c.wear.erased(12 * Block, NorWear::SlowMs + 50, true);
    const auto s = c.summary();
    TEST_ASSERT_EQUAL(1, s.errors);
    TEST_ASSERT_EQUAL(2, s.total);
    TEST_ASSERT_EQUAL(NorWear::SlowMs + 50, s.slowestMs);
}

// A page whose program failed stays blank: the pages written after it still count after a restart, and
// what it held is counted as lost, also across the restart.
void test_a_failed_log_write_leaves_the_later_pages_counted() {
    {
        Counter c;
        TEST_ASSERT_TRUE(c.wear.open());
        erase(2, NorWear::Entries);
        TEST_ASSERT_TRUE(c.wear.flush());
        erase(3, 50);
        test::nor.operationsLeft = 0; // The program fails outright: the page stays erased.
        TEST_ASSERT_FALSE(c.wear.flush());
        test::nor.restore();
        erase(4, NorWear::Entries);
        TEST_ASSERT_TRUE(c.wear.flush());
    }
    Counter c;
    TEST_ASSERT_TRUE(c.wear.open());
    const auto s = c.summary();
    TEST_ASSERT_EQUAL(2 * NorWear::Entries, s.total);
    TEST_ASSERT_EQUAL(50, s.lost);
}

// The warning (Settings, Recovery): from 80 % of the rated erases of one block, or the third error.
// One or two errors are a number on the storage page only: a single verify miss (a cut write, noise)
// must not turn the start-up warning on for good.
void test_the_warning_starts_at_80_percent_or_three_errors() {
    NorWear::Summary s;
    s.maxErases = NorWear::RatedErases * 4 / 5 - 1;
    TEST_ASSERT_FALSE(s.warning());
    TEST_ASSERT_EQUAL(79, s.percent());
    s.maxErases = NorWear::RatedErases * 4 / 5;
    TEST_ASSERT_TRUE(s.warning());
    TEST_ASSERT_EQUAL(80, s.percent());
    s.maxErases = 10;
    s.errors = 1;
    TEST_ASSERT_FALSE(s.warning());
    s.errors = 2;
    TEST_ASSERT_FALSE(s.warning());
    s.errors = 3;
    TEST_ASSERT_TRUE(s.warning());
    s.maxErases = 0xffffffffu; // No overflow on the way to a percent.
    TEST_ASSERT_EQUAL(uint32_t(0xffffffffull * 100 / NorWear::RatedErases), s.percent());
}

// A fold that fails (a worn copy block) is not tried again on every idle pass: five erases and a stall
// each time. The next start tries again.
void test_a_failed_fold_is_not_retried_until_the_next_start() {
    Counter c;
    TEST_ASSERT_TRUE(c.wear.open());
    for (uint32_t i = 0; i < 3 * NorWear::LogEntries / 4 + 10; ++i) erase(1 + i % 50, 1);
    TEST_ASSERT_TRUE(c.wear.flush());
    TEST_ASSERT_TRUE(c.wear.due());
    test::nor.operationsLeft = 2; // Two of the copy's erases, then every operation fails.
    TEST_ASSERT_FALSE(c.wear.fold(scratch));
    test::nor.restore();
    TEST_ASSERT_FALSE(c.wear.due());
    Counter again;
    TEST_ASSERT_TRUE(again.wear.open());
    TEST_ASSERT_TRUE(again.wear.due());
}

// A cut while a new log block is prepared (its erase, its header), stopped outright or half done: the
// pages before it all count, none twice.
void test_a_cut_while_the_log_takes_its_next_block_keeps_the_earlier_pages() {
    constexpr uint32_t Full = (NorWear::Pages - 1) * NorWear::Entries; // A whole log block.
    for (int torn = 0; torn < 2; ++torn) {
        for (int cut = 0; cut < 4; ++cut) {
            test::nor = {};
            {
                Counter c;
                TEST_ASSERT_TRUE(c.wear.open());
                erase(5, Full);
                TEST_ASSERT_TRUE(c.wear.flush());
                erase(6, 10);
                test::nor.operationsLeft = cut;
                test::nor.torn = torn;
                c.wear.flush();
                test::nor.restore();
                test::nor.torn = false;
            }
            Counter c;
            TEST_ASSERT_TRUE(c.wear.open());
            const auto s = c.summary();
            TEST_ASSERT_TRUE(s.total == Full || s.total == Full + 10);
            TEST_ASSERT_EQUAL(Full, s.maxErases);
        }
    }
}

// A cut while the first copy is made on an empty room: the next start makes it again, counting from 0.
void test_a_cut_while_the_first_copy_is_made_starts_again() {
    for (int torn = 0; torn < 2; ++torn) {
        for (int cut = 0; cut < 7; ++cut) {
            test::nor = {};
            {
                Counter c;
                test::nor.operationsLeft = cut;
                test::nor.torn = torn;
                c.wear.open();
                test::nor.restore();
                test::nor.torn = false;
            }
            Counter c;
            TEST_ASSERT_TRUE(c.wear.open());
            erase(7, 3);
            TEST_ASSERT_EQUAL(3, c.summary().total);
        }
    }
}

// A slow erase through the driver's hook: its time logged (the chip's erase time, eraseMs).
void test_a_slow_erase_through_the_driver_is_logged() {
    Counter c;
    TEST_ASSERT_TRUE(c.wear.open());
    test::nor.eraseMs = NorWear::SlowMs + 7;
    erase(3, 1);
    test::nor.eraseMs = 0;
    TEST_ASSERT_EQUAL(NorWear::SlowMs + 7, c.summary().slowestMs);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_a_failed_fold_is_not_retried_until_the_next_start);
    RUN_TEST(test_a_cut_while_the_log_takes_its_next_block_keeps_the_earlier_pages);
    RUN_TEST(test_a_cut_while_the_first_copy_is_made_starts_again);
    RUN_TEST(test_a_slow_erase_through_the_driver_is_logged);
    RUN_TEST(test_the_warning_starts_at_80_percent_or_three_errors);
    RUN_TEST(test_the_driver_s_erases_are_counted_per_block);
    RUN_TEST(test_the_counts_survive_a_restart_once_flushed);
    RUN_TEST(test_a_fold_keeps_the_counts_and_adds_none_of_its_own);
    RUN_TEST(test_a_cut_during_a_fold_loses_nothing_and_counts_nothing_twice);
    RUN_TEST(test_a_cut_during_a_log_write_keeps_the_earlier_pages);
    RUN_TEST(test_a_full_log_counts_what_it_drops);
    RUN_TEST(test_only_a_failed_verify_counts_as_an_error);
    RUN_TEST(test_a_failed_log_write_leaves_the_later_pages_counted);
    return UNITY_END();
}
