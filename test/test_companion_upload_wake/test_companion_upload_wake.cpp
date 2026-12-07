// When the instrument wakes the sleeping Wireless Module, and puts it back to sleep. A module the user left
// on (bve#443, fork #52) is woken at the instrument's start as the user's and stays on. While it is left on
// and asleep (its own idle sleep), the instrument wakes it quietly to send files (fork #29, developer
// 2026-12-06): after a file the module sends is written while sending is on, and every 15 min while files
// wait; never below the battery threshold of #22. A module woken quietly sleeps again once nothing is left to
// send, no network comes, or it turns out not to send files; one the user woke or touched is left alone.
// A module the user turned off is never woken (fork #47).
#include "openosc/companion/upload_wake.hpp"
#include <initializer_list>
#include <unity.h>

using namespace openosc::companion;
using Action = UploadWake::Action;
using Phase = UploadWake::Phase;

namespace {
// The module left on (fork #52), the battery's verdict in.
UploadWake::Input in(uint32_t now, Phase phase, UploadState state, uint32_t published = 0, bool address = true,
                     bool low = false, bool clockNeeded = false, bool timeValid = false) {
    return {now, phase, state, published, address, low, clockNeeded, timeValid, false, false, true, false};
}
UploadWake::Input off(UploadWake::Input input) { // The user turned the module off.
    input.left = false;
    return input;
}
// A module left on, with sending on, that fell asleep idle; then a file written at `now`: the quiet wake.
// One file is published from here on.
void quietWake(UploadWake &wake, uint32_t now) {
    wake.poll(in(0, Phase::Awake, UploadState::Empty)); // The user's: no start wake.
    wake.poll(in(0, Phase::Asleep, UploadState::Unknown));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(now, Phase::Asleep, UploadState::Unknown, 1))));
    TEST_ASSERT_TRUE(wake.quiet());
}
} // namespace

void setUp() {}
void tearDown() {}

// A module the user left on (bve#443, fork #52) is woken at the start as the user's: it stays on, whatever
// it has to send, until its own idle sleep.
void test_the_start_wakes_a_module_left_on_and_keeps_it() {
    UploadWake wake;
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(100, Phase::Asleep, UploadState::Unknown))));
    TEST_ASSERT_FALSE(wake.quiet());
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(200, Phase::Waking, UploadState::Unknown))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1200, Phase::Awake, UploadState::Off))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(700000, Phase::Awake, UploadState::Empty))));
}
// A module the user turned off is never woken (fork #47): not at the start, not for a file written while
// sending is on, not for the files that wait.
void test_a_module_the_user_turned_off_is_never_woken() {
    UploadWake wake;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(100, Phase::Asleep, UploadState::Unknown)))));
    // The user wakes it, it reports files waiting, the user turns it off again.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1000, Phase::Waking, UploadState::Unknown))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(2000, Phase::Awake, UploadState::Pending))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(3000, Phase::Other, UploadState::Pending)))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(4000, Phase::Asleep, UploadState::Unknown)))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(5000, Phase::Asleep, UploadState::Unknown, 1)))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(5000 + UploadWake::RetryMs, Phase::Asleep, UploadState::Unknown, 1)))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(5000 + UploadWake::MaxRetryMs, Phase::Asleep, UploadState::Unknown, 2)))));
}
// Turned on again, it is woken for the next file as before: the file written while it was off is the
// module's to find.
void test_a_module_left_on_again_is_woken_for_the_next_file() {
    UploadWake wake;
    wake.poll(off(in(100, Phase::Asleep, UploadState::Unknown)));
    wake.poll(off(in(5000, Phase::Asleep, UploadState::Unknown, 1))); // Written while it is off.
    wake.poll(in(6000, Phase::Waking, UploadState::Unknown, 1));      // The user wakes it.
    wake.poll(in(7000, Phase::Awake, UploadState::Empty, 1));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(900000, Phase::Asleep, UploadState::Unknown, 1)))); // Its idle sleep.
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(901000, Phase::Asleep, UploadState::Unknown, 2))));
    TEST_ASSERT_TRUE(wake.quiet());
}
void test_no_wake_below_the_battery_threshold() {
    UploadWake wake;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(100, Phase::Asleep, UploadState::Unknown, 0, true, true))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(200, Phase::Asleep, UploadState::Empty, 1, true, true))));
}
void test_the_user_s_module_is_left_alone() {
    UploadWake wake;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(100, Phase::Awake, UploadState::Unknown)))); // Already on.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(30000, Phase::Awake, UploadState::Empty))));
}
void test_a_written_file_wakes_it_when_sending_is_on() {
    UploadWake wake;
    wake.poll(in(0, Phase::Awake, UploadState::Empty)); // The user's: no start wake.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1000, Phase::Asleep, UploadState::Empty))));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(2000, Phase::Asleep, UploadState::Empty, 1))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(2100, Phase::Waking, UploadState::Unknown, 1))));
    // Woken, the module reports Pending until it has looked at the folders, then sends and empties.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(3000, Phase::Awake, UploadState::Pending, 1))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(9000, Phase::Awake, UploadState::Pending, 2)))); // Another file.
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(12000, Phase::Awake, UploadState::Empty, 2))));
}
void test_a_written_file_does_not_wake_it_when_sending_is_off_or_unknown() {
    for (auto state : {UploadState::Off, UploadState::Unknown}) {
        UploadWake wake;
        wake.poll(in(0, Phase::Awake, state));
        TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1000, Phase::Asleep, state, 5))));
    }
}
void test_waiting_files_wake_it_every_15_minutes() {
    UploadWake wake;
    quietWake(wake, 0);
    wake.poll(in(1000, Phase::Awake, UploadState::Pending, 1));
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(601000, Phase::Awake, UploadState::Pending, 1)))); // The server fails.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(899999, Phase::Asleep, UploadState::Pending, 1))));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(900000, Phase::Asleep, UploadState::Pending, 1))));
}
// A module that no longer reports its upload state (an older firmware put on it since) sleeps again.
void test_a_quiet_wake_without_an_upload_state_sleeps_again() {
    UploadWake wake;
    quietWake(wake, 0);
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1000, Phase::Awake, UploadState::Unknown, 1))));
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(11000, Phase::Awake, UploadState::Unknown, 1))));
}
// Files that cannot go (the server keeps failing): a module woken for them sleeps after MaxQuietMs and
// tries again 15 minutes after that wake.
void test_a_quiet_wake_ends_after_ten_minutes() {
    UploadWake wake;
    quietWake(wake, 0);
    wake.poll(in(1000, Phase::Awake, UploadState::Pending, 1));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(600999, Phase::Awake, UploadState::Pending, 1))));
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(601000, Phase::Awake, UploadState::Pending, 1))));
}
// A quiet wake also sets the instrument's clock (developer 2026-12-06, #11): asked once the module has the
// time, waited for while it has a Station address, up to a minute.
void test_a_quiet_wake_sets_the_clock() {
    UploadWake wake;
    quietWake(wake, 0);
    // Sending is off since, but the time is not there yet: stay awake.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1000, Phase::Awake, UploadState::Off, 1, true, false, true, false))));
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(4000, Phase::Awake, UploadState::Off, 1, true, false, true, true))));
    // The link was busy: asked again until it takes the request, then not again.
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(4050, Phase::Awake, UploadState::Off, 1, true, false, true, true))));
    wake.clockSent();
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(4100, Phase::Awake, UploadState::Off, 1, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(4200, Phase::Awake, UploadState::Off, 1, true, false, false, true))));
}
void test_no_wait_for_the_clock_without_a_network() {
    UploadWake wake;
    quietWake(wake, 0);
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(1000, Phase::Awake, UploadState::Off, 1, false, false, true, false))));
}
void test_the_clock_wait_ends_after_a_minute() {
    UploadWake wake;
    quietWake(wake, 0);
    wake.poll(in(1000, Phase::Awake, UploadState::Empty, 1, true, false, true, false));
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(61000, Phase::Awake, UploadState::Empty, 1, true, false, true, false))));
}
// The link forgets the module's status when it sleeps (Link::finish): the last state reported awake counts.
void test_the_state_reported_awake_counts_while_asleep() {
    UploadWake wake;
    wake.poll(in(0, Phase::Awake, UploadState::Empty));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(1000, Phase::Asleep, UploadState::Unknown, 1))));
    wake.poll(in(2000, Phase::Awake, UploadState::Pending, 1));
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(602000, Phase::Awake, UploadState::Pending, 1))));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(901000, Phase::Asleep, UploadState::Unknown, 1))));
}
// Someone on the module (an SCPI session, a phone on its access point): no longer the quiet wake's module.
void test_a_client_takes_over_a_quiet_wake() {
    UploadWake wake;
    quietWake(wake, 0);
    UploadWake::Input input = in(1000, Phase::Awake, UploadState::Off, 1);
    input.inUse = true;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(input)));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(2000, Phase::Awake, UploadState::Off, 1))));
}
// No network at the wakes for waiting files (the field, an access point): the pause doubles up to 4 h; a new
// file or the user starts it again from 15 minutes.
void test_no_network_waits_longer_each_time() {
    UploadWake wake;
    quietWake(wake, 0);
    wake.poll(in(1000, Phase::Awake, UploadState::Pending, 1, false));
    wake.poll(in(61000, Phase::Awake, UploadState::Pending, 1, false)); // Sleep: no network.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1799999, Phase::Asleep, UploadState::Unknown, 1))));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(1800000, Phase::Asleep, UploadState::Unknown, 1)))); // 30 min.
    wake.poll(in(1801000, Phase::Awake, UploadState::Pending, 1, false));
    wake.poll(in(1861000, Phase::Awake, UploadState::Pending, 1, false));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1800000 + 3599999, Phase::Asleep, UploadState::Unknown, 1))));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(1800000 + 3600000, Phase::Asleep, UploadState::Unknown, 1)))); // 1 h.
}
// A file still being read (the instrument sees file requests) keeps the quiet wake past 10 minutes, up to an hour.
void test_a_transfer_keeps_the_quiet_wake() {
    UploadWake wake;
    quietWake(wake, 0);
    wake.poll(in(1000, Phase::Awake, UploadState::Pending, 1));
    UploadWake::Input reading = in(601000, Phase::Awake, UploadState::Pending, 1);
    reading.transferring = true;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(reading)));
    reading.now = 1000 + 3600000;
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(reading)));
}
// A file written just before the sleep: the module reports Empty until it reads the folder again.
void test_a_file_written_while_awake_waits_for_the_module() {
    UploadWake wake;
    quietWake(wake, 0);
    wake.poll(in(1000, Phase::Awake, UploadState::Pending, 1));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(2000, Phase::Awake, UploadState::Empty, 2))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(60000, Phase::Awake, UploadState::Empty, 2))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(61000, Phase::Awake, UploadState::Pending, 2)))); // Seen.
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(62000, Phase::Awake, UploadState::Empty, 2))));
}
void test_the_user_takes_over_a_quiet_wake() {
    UploadWake wake;
    quietWake(wake, 0);
    wake.user();
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(2000, Phase::Awake, UploadState::Empty, 1))));
}
// The battery's verdict on the companion takes a window or more (BatteryGauge::companionSettled): the start
// waits for it instead of waking a module the threshold of #22 would stop seconds later.
void test_the_start_waits_for_the_battery_s_verdict() {
    UploadWake wake;
    auto early = in(100, Phase::Asleep, UploadState::Unknown);
    early.settling = true;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early)));
    early.now = 1900;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early)));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(2100, Phase::Asleep, UploadState::Unknown))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(2200, Phase::Waking, UploadState::Unknown))));
}
// A gauge that gives no verdict (its ADC did not start) does not hold the start for ever: SettleMs from the
// first pass of the main loop, where the gauge's windows begin too, however long the boot before it took.
void test_the_start_does_not_wait_for_a_verdict_that_never_comes() {
    UploadWake wake;
    auto early = in(20000, Phase::Asleep, UploadState::Unknown); // A slow boot: the disk check, the fonts.
    early.settling = true;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early)));
    early.now = 20000 + UploadWake::SettleMs - 1;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early)));
    early.now = 20000 + UploadWake::SettleMs;
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(early)));
}
// The power is remembered as on (Preferences::companionPower) once the user's module answers, as upstream
// does (bve#443): a wake nothing answers (no module fitted, one that is updating) is not kept.
void test_left_on_once_the_user_s_module_answers() {
    UploadWake wake;
    wake.poll(off(in(100, Phase::Waking, UploadState::Unknown))); // The Power row or F1.
    TEST_ASSERT_FALSE(wake.leftOn());
    wake.poll(off(in(3000, Phase::Asleep, UploadState::Unknown))); // No reply.
    TEST_ASSERT_FALSE(wake.leftOn());
    wake.poll(off(in(4000, Phase::Waking, UploadState::Unknown)));
    wake.poll(off(in(5000, Phase::Awake, UploadState::Unknown))); // Its Hello.
    TEST_ASSERT_TRUE(wake.leftOn());
    wake.poll(in(6000, Phase::Other, UploadState::Unknown)); // Stopping.
    TEST_ASSERT_FALSE(wake.leftOn());
}
// A module the instrument woke to send files is not the user's until they take it over.
void test_a_quiet_wake_is_not_left_on_until_the_user_takes_it() {
    UploadWake wake;
    quietWake(wake, 0);
    wake.poll(in(1000, Phase::Awake, UploadState::Pending, 1));
    TEST_ASSERT_FALSE(wake.leftOn());
    wake.user();
    wake.poll(in(2000, Phase::Awake, UploadState::Pending, 1));
    TEST_ASSERT_TRUE(wake.leftOn());
}
// Below the threshold at the start: asleep, and not woken later in this run when the cell recovers (as a
// module the threshold stopped stays asleep until woken).
void test_a_low_battery_at_the_start_leaves_it_asleep() {
    UploadWake wake;
    auto early = in(100, Phase::Asleep, UploadState::Unknown);
    early.settling = true;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early)));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(6100, Phase::Asleep, UploadState::Unknown, 0, true, true))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(600000, Phase::Asleep, UploadState::Unknown))));
}
// The user woke it before the verdict came: theirs already.
void test_a_module_woken_before_the_verdict_is_left_alone() {
    UploadWake wake;
    auto early = in(100, Phase::Asleep, UploadState::Unknown);
    early.settling = true;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early)));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(2100, Phase::Waking, UploadState::Unknown))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(700000, Phase::Awake, UploadState::Empty))));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_start_wakes_a_module_left_on_and_keeps_it);
    RUN_TEST(test_a_module_the_user_turned_off_is_never_woken);
    RUN_TEST(test_a_module_left_on_again_is_woken_for_the_next_file);
    RUN_TEST(test_no_wake_below_the_battery_threshold);
    RUN_TEST(test_the_user_s_module_is_left_alone);
    RUN_TEST(test_a_written_file_wakes_it_when_sending_is_on);
    RUN_TEST(test_a_written_file_does_not_wake_it_when_sending_is_off_or_unknown);
    RUN_TEST(test_waiting_files_wake_it_every_15_minutes);
    RUN_TEST(test_a_quiet_wake_without_an_upload_state_sleeps_again);
    RUN_TEST(test_a_quiet_wake_ends_after_ten_minutes);
    RUN_TEST(test_a_quiet_wake_sets_the_clock);
    RUN_TEST(test_no_wait_for_the_clock_without_a_network);
    RUN_TEST(test_the_clock_wait_ends_after_a_minute);
    RUN_TEST(test_the_state_reported_awake_counts_while_asleep);
    RUN_TEST(test_a_client_takes_over_a_quiet_wake);
    RUN_TEST(test_no_network_waits_longer_each_time);
    RUN_TEST(test_a_transfer_keeps_the_quiet_wake);
    RUN_TEST(test_a_file_written_while_awake_waits_for_the_module);
    RUN_TEST(test_the_user_takes_over_a_quiet_wake);
    RUN_TEST(test_the_start_waits_for_the_battery_s_verdict);
    RUN_TEST(test_the_start_does_not_wait_for_a_verdict_that_never_comes);
    RUN_TEST(test_left_on_once_the_user_s_module_answers);
    RUN_TEST(test_a_quiet_wake_is_not_left_on_until_the_user_takes_it);
    RUN_TEST(test_a_low_battery_at_the_start_leaves_it_asleep);
    RUN_TEST(test_a_module_woken_before_the_verdict_is_left_alone);
    return UNITY_END();
}
