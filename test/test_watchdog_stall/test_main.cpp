// Who records a stall (fork #42): the main loop's own service, in a wait that still services, or the ms tick,
// which also sees a loop that services nothing and an interrupt that never returns (StallWatch). Times are
// WatchdogPolicy's: feeding stops StallMs after the last progress.
#include "openosc/platform/watchdog_policy.hpp"
#include <unity.h>

using openosc::StallWatch;
using openosc::WatchdogPolicy;

namespace {
constexpr uint32_t Start = 1000, Stall = WatchdogPolicy::StallMs;

void test_the_tick_records_once_when_feeding_stops() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall - 1, false)); // Still fed.
    TEST_ASSERT_TRUE(watch.due(policy, Start + Stall, false));
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall + 1, false)); // Once a stall.
    TEST_ASSERT_TRUE(watch.noted());
}
void test_the_loops_own_record_is_not_written_over() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall, true)); // Watchdog::service recorded it first.
    TEST_ASSERT_FALSE(watch.noted());
}
void test_a_halt_is_no_stall() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    policy.halt(); // A fatal error or a broken stack guard: its own record stands.
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall + 500, false));
}
void test_the_next_pass_ends_the_stall() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    TEST_ASSERT_TRUE(watch.due(policy, Start + Stall, false));
    policy.heartbeat(Start + Stall + 200); // The loop went on after all.
    TEST_ASSERT_TRUE(watch.clear());       // The tick's record is to be taken back.
    TEST_ASSERT_FALSE(watch.clear());
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall + 300, false));
    TEST_ASSERT_TRUE(watch.due(policy, Start + 2 * Stall + 200, false)); // The next stall is recorded again.
}
void test_progress_in_a_long_operation_keeps_the_tick_quiet() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    for (uint32_t at = Start + 1000; at <= Start + 20000; at += 1000) { // A save of 20 s reporting every second.
        policy.progress(at);
        TEST_ASSERT_FALSE(watch.due(policy, at + 999, false));
    }
}
void test_the_tick_clock_may_wrap() {
    WatchdogPolicy policy; policy.begin(0xfffffc00u);
    StallWatch watch;
    TEST_ASSERT_FALSE(watch.due(policy, 0xfffffc00u + Stall - 1, false));
    TEST_ASSERT_TRUE(watch.due(policy, 0xfffffc00u + Stall, false)); // Past zero.
}
}

void setUp() {}
void tearDown() {}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_tick_records_once_when_feeding_stops);
    RUN_TEST(test_the_loops_own_record_is_not_written_over);
    RUN_TEST(test_a_halt_is_no_stall);
    RUN_TEST(test_the_next_pass_ends_the_stall);
    RUN_TEST(test_progress_in_a_long_operation_keeps_the_tick_quiet);
    RUN_TEST(test_the_tick_clock_may_wrap);
    return UNITY_END();
}
