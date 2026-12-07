// The ms tick's part in recording a stall (fork #42, StallWatch): the main loop's own service records one only
// from a wait that still services; the tick also sees a loop that services nothing and an interrupt that never
// returns. Times are WatchdogPolicy's: feeding stops StallMs after the last progress.
#include "openosc/platform/watchdog_policy.hpp"
#include <unity.h>

using openosc::StallWatch;
using openosc::WatchdogPolicy;

namespace {
constexpr uint32_t Start = 1000, Stall = WatchdogPolicy::StallMs;

void test_the_tick_records_once_when_feeding_stops() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall - 1)); // Still fed.
    TEST_ASSERT_FALSE(watch.noted());
    TEST_ASSERT_TRUE(watch.due(policy, Start + Stall));
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall + 1)); // Once a stall.
    TEST_ASSERT_TRUE(watch.noted());
}
void test_a_halt_is_no_stall() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    policy.halt(); // A fatal error, a broken stack guard, an assertion: its own record stands.
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall + 500));
}
void test_the_next_pass_ends_the_stall() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    TEST_ASSERT_TRUE(watch.due(policy, Start + Stall));
    policy.heartbeat(Start + Stall + 200); // The loop went on after all.
    TEST_ASSERT_TRUE(watch.clear());       // The tick's record is to be taken back.
    TEST_ASSERT_FALSE(watch.clear());
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall + 300));
    TEST_ASSERT_TRUE(watch.due(policy, Start + 2 * Stall + 200)); // The next stall is recorded again.
}
void test_progress_in_a_long_operation_keeps_the_tick_quiet() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    for (uint32_t at = Start + 1000; at <= Start + 20000; at += 1000) { // A save of 20 s reporting every second.
        policy.progress(at);
        TEST_ASSERT_FALSE(watch.due(policy, at + 999));
    }
    TEST_ASSERT_FALSE(watch.clear()); // Nothing to take back.
}
// One pass: a slow step that went on (a NOR sector of 3.2 s), then a hang for good. The hang is the record.
void test_a_second_stall_in_the_same_pass_is_recorded_anew() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    TEST_ASSERT_TRUE(watch.due(policy, Start + Stall));
    policy.progress(Start + Stall + 200); // The slow step ended: feeding resumes, no heartbeat yet.
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall + 201));
    TEST_ASSERT_FALSE(watch.noted());
    TEST_ASSERT_TRUE(watch.due(policy, Start + 2 * Stall + 200)); // The hang.
    TEST_ASSERT_TRUE(watch.noted());
}
// The first stall's record still stands after feeding resumed: the pass's end takes it back.
void test_a_stall_that_went_on_is_taken_back_at_the_next_pass() {
    WatchdogPolicy policy; policy.begin(Start);
    StallWatch watch;
    TEST_ASSERT_TRUE(watch.due(policy, Start + Stall));
    policy.progress(Start + Stall + 200);
    TEST_ASSERT_FALSE(watch.due(policy, Start + Stall + 201));
    policy.heartbeat(Start + Stall + 400);
    TEST_ASSERT_TRUE(watch.clear());
}
void test_the_tick_clock_may_wrap() {
    WatchdogPolicy policy; policy.begin(0xfffffc00u);
    StallWatch watch;
    TEST_ASSERT_FALSE(watch.due(policy, 0xfffffc00u + Stall - 1));
    TEST_ASSERT_TRUE(watch.due(policy, 0xfffffc00u + Stall)); // Past zero.
}
}

void setUp() {}
void tearDown() {}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_tick_records_once_when_feeding_stops);
    RUN_TEST(test_a_halt_is_no_stall);
    RUN_TEST(test_the_next_pass_ends_the_stall);
    RUN_TEST(test_progress_in_a_long_operation_keeps_the_tick_quiet);
    RUN_TEST(test_a_second_stall_in_the_same_pass_is_recorded_anew);
    RUN_TEST(test_a_stall_that_went_on_is_taken_back_at_the_next_pass);
    RUN_TEST(test_the_tick_clock_may_wrap);
    return UNITY_END();
}
