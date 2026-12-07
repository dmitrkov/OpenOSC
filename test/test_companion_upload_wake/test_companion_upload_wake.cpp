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
    return {now, phase, state, published, address, low, clockNeeded, timeValid, false, false, true, false, false};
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
    // Not woken: told once that its files wait (Action::Hint), and nothing after that.
    TEST_ASSERT_EQUAL(int(Action::Hint), int(wake.poll(off(in(5000 + UploadWake::RetryMs, Phase::Asleep, UploadState::Unknown, 1)))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(5000 + UploadWake::MaxRetryMs, Phase::Asleep, UploadState::Unknown, 2)))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(5000 + 2 * UploadWake::MaxRetryMs, Phase::Asleep, UploadState::Unknown, 2)))));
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
    // The link was busy: asked again until it takes the request, then not while the answer is on its way.
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(4050, Phase::Awake, UploadState::Off, 1, true, false, true, true))));
    wake.clockSent(4050);
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(4100, Phase::Awake, UploadState::Off, 1, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(4200, Phase::Awake, UploadState::Off, 1, true, false, false, true))));
}
// The instrument takes the time from any module that is on and has it, the user's too (bve#443, fork #55):
// asked again every ClockRetryMs until the time is there.
void test_the_user_s_module_sets_the_clock() {
    UploadWake wake;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(0, Phase::Awake, UploadState::Empty, 0, true, false, true, false)))); // No time on the module yet.
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(1000, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(1050, Phase::Awake, UploadState::Empty, 0, true, false, true, true)))); // The link was busy.
    wake.clockSent(1050);
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1100, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1050 + UploadWake::ClockRetryMs - 1, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(1050 + UploadWake::ClockRetryMs, Phase::Awake, UploadState::Empty, 0, true, false, true, true)))); // The answer was lost.
    wake.clockSent(1050 + UploadWake::ClockRetryMs);
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(20000, Phase::Awake, UploadState::Empty, 0, true, false, false, true)))); // The time is there.
    TEST_ASSERT_FALSE(wake.quiet()); // Still the user's: never put to sleep for it.
}
// A module that says it has the time and does not give it is asked ClockAsks times while it is on, no more:
// each request counts as use on the module (its idle sleep starts again) and an expiry restarts the link.
// Off and on again, it is asked anew.
void test_the_clock_is_asked_three_times_at_most() {
    UploadWake wake;
    wake.poll(in(0, Phase::Awake, UploadState::Empty, 0, true, false, true, true)); // The instrument's start.
    uint32_t now = 1000;
    for (unsigned i = 0; i < UploadWake::ClockAsks; ++i, now += UploadWake::ClockRetryMs) {
        TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(now, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
        wake.clockSent(now);
        // An expiry restarts the link (LinkRecovery): its Hello and the module on again do not start the count anew.
        wake.poll(in(now + 2000, Phase::Waking, UploadState::Unknown, 0, true, false, true, false));
    }
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(now, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(now + 60000, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
    wake.poll(in(now + 70000, Phase::Asleep, UploadState::Unknown, 0, true, false, true, false)); // Its idle sleep.
    wake.poll(in(now + 80000, Phase::Waking, UploadState::Unknown, 0, true, false, true, false));
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(now + 81000, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
}
// A link that never takes the request does not keep a quiet wake past its ten minutes.
void test_a_clock_the_link_does_not_take_does_not_keep_the_quiet_wake() {
    UploadWake wake;
    quietWake(wake, 0);
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(1000, Phase::Awake, UploadState::Pending, 1, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(600999, Phase::Awake, UploadState::Pending, 1, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::Sleep), int(wake.poll(in(601000, Phase::Awake, UploadState::Pending, 1, true, false, true, true))));
}
// The module's clock becomes valid again after a request (another network, a browser on its access point):
// asked at once, not ClockRetryMs after the last request.
void test_the_clock_is_asked_at_once_when_the_module_gets_the_time() {
    UploadWake wake;
    wake.poll(in(0, Phase::Awake, UploadState::Empty, 0, true, false, true, true)); // The instrument's start.
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(1000, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
    wake.clockSent(1000);
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1100, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(1200, Phase::Awake, UploadState::Empty, 0, true, false, true, false))));
    TEST_ASSERT_EQUAL(int(Action::Clock), int(wake.poll(in(1300, Phase::Awake, UploadState::Empty, 0, true, false, true, true))));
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
// "The module sends files" as the settings keep it (Preferences::companionUpload): its last report in this
// run; until it reports, what was kept before. Asleep it reports nothing: the last report stands.
void test_sending_is_kept_as_the_module_last_reported_it() {
    UploadWake wake;
    TEST_ASSERT_TRUE(wake.sends(true));
    TEST_ASSERT_FALSE(wake.sends(false));
    wake.poll(in(0, Phase::Awake, UploadState::Empty));
    TEST_ASSERT_TRUE(wake.sends(false));
    wake.poll(in(1000, Phase::Awake, UploadState::Pending));
    TEST_ASSERT_TRUE(wake.sends(false));
    wake.poll(in(2000, Phase::Awake, UploadState::Off));
    TEST_ASSERT_FALSE(wake.sends(true));
    wake.poll(off(in(3000, Phase::Asleep, UploadState::Unknown)));
    TEST_ASSERT_FALSE(wake.sends(true));
}
// A file written while the module is off and sending was on waits for the module: told once in a run
// (developer 2026-12-07), after the notice of the file's own save has had its 3 s.
void test_a_file_written_while_the_module_is_off_is_told_once() {
    UploadWake wake;
    auto idle = off(in(100, Phase::Asleep, UploadState::Unknown));
    idle.sends = true;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
    idle.now = 5000;
    idle.published = 1;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
    idle.now = 5000 + UploadWake::HintDelayMs - 1;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
    idle.now = 5000 + UploadWake::HintDelayMs;
    TEST_ASSERT_EQUAL(int(Action::Hint), int(wake.poll(idle)));
    idle.now += 100;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
    idle.now = 60000;
    idle.published = 2; // The next file: not again.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
    idle.now = 60000 + UploadWake::HintDelayMs;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
}
// Sending reported on in this run, then the user turns the module off: told as well, whatever was kept.
void test_the_hint_follows_the_state_reported_in_this_run() {
    UploadWake wake;
    wake.poll(in(0, Phase::Awake, UploadState::Empty));
    wake.poll(off(in(1000, Phase::Other, UploadState::Empty))); // Stopping: the Power row.
    wake.poll(off(in(2000, Phase::Asleep, UploadState::Unknown)));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(off(in(5000, Phase::Asleep, UploadState::Unknown, 1)))));
    TEST_ASSERT_EQUAL(int(Action::Hint), int(wake.poll(off(in(5000 + UploadWake::HintDelayMs, Phase::Asleep, UploadState::Unknown, 1)))));
}
// A module that does not send files, or was never seen to: nothing to tell.
void test_no_hint_when_the_module_does_not_send_files() {
    UploadWake never;
    never.poll(off(in(100, Phase::Asleep, UploadState::Unknown)));
    never.poll(off(in(5000, Phase::Asleep, UploadState::Unknown, 1)));
    TEST_ASSERT_EQUAL(int(Action::None), int(never.poll(off(in(5000 + UploadWake::HintDelayMs, Phase::Asleep, UploadState::Unknown, 1)))));
    UploadWake switchedOff;
    auto kept = off(in(0, Phase::Awake, UploadState::Off)); // Kept as on, but it reports sending off now.
    kept.sends = true;
    switchedOff.poll(kept);
    kept.phase = Phase::Asleep;
    kept.state = UploadState::Unknown;
    kept.now = 2000;
    switchedOff.poll(kept);
    kept.now = 5000;
    kept.published = 1;
    switchedOff.poll(kept);
    kept.now = 5000 + UploadWake::HintDelayMs;
    TEST_ASSERT_EQUAL(int(Action::None), int(switchedOff.poll(kept)));
}
// The user turns the module on before the hint is due: dropped, the module finds the file. A file written
// after it is turned off again is told.
void test_the_hint_is_dropped_when_the_user_turns_the_module_on() {
    UploadWake wake;
    auto idle = off(in(100, Phase::Asleep, UploadState::Unknown));
    idle.sends = true;
    wake.poll(idle);
    idle.now = 5000;
    idle.published = 1;
    wake.poll(idle);
    auto waking = idle;
    waking.now = 6000;
    waking.phase = Phase::Waking; // F1.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(waking)));
    idle.now = 5000 + UploadWake::HintDelayMs; // No reply: asleep again.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
    idle.now = 20000;
    idle.published = 2;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
    idle.now = 20000 + UploadWake::HintDelayMs;
    TEST_ASSERT_EQUAL(int(Action::Hint), int(wake.poll(idle)));
}
// The Wireless Module menu's "Send files" row (developer 2026-12-07): what the module does with new files
// while it is on, and that it is off otherwise, whatever it last reported: after an update nothing is kept
// yet, and the row is where a user looks when files stop arriving.
void test_the_send_files_row() {
    using T = openosc::i18n::TextId;
    TEST_ASSERT_EQUAL(int(T::Off), int(uploadRow(false, true, UploadState::Off)));
    TEST_ASSERT_EQUAL(int(T::On), int(uploadRow(false, true, UploadState::Empty)));
    TEST_ASSERT_EQUAL(int(T::CompanionUploadPending), int(uploadRow(false, true, UploadState::Pending)));
    TEST_ASSERT_EQUAL(int(T::CompanionUpdateEsp), int(uploadRow(false, true, UploadState::Unknown))); // An older module.
    TEST_ASSERT_EQUAL(int(T::CompanionUploadModuleOff), int(uploadRow(true, false, UploadState::Unknown)));
    TEST_ASSERT_EQUAL(int(T::CompanionUploadModuleOff), int(uploadRow(true, false, UploadState::Pending))); // A stale report.
    // Not off and no status yet (waking, no reply, Wireless SWD, awake before its first Status): nothing, not
    // "Update ESP" for a module that only has not told yet, nor "off" beside the Power row's "No reply".
    TEST_ASSERT_EQUAL(int(T::Count), int(uploadRow(false, false, UploadState::Unknown)));
}
// A file the module had not sent when the user turned it off waits too: written while it was awake and not
// yet seen by it, or waiting at its last report.
void test_files_the_module_had_not_sent_are_told_when_it_is_turned_off() {
    UploadWake unseen;
    unseen.poll(in(0, Phase::Awake, UploadState::Empty));
    unseen.poll(in(1000, Phase::Awake, UploadState::Empty, 1)); // Written: the module has not looked yet.
    unseen.poll(off(in(2000, Phase::Other, UploadState::Empty, 1))); // F1.
    TEST_ASSERT_EQUAL(int(Action::None), int(unseen.poll(off(in(3000, Phase::Asleep, UploadState::Unknown, 1)))));
    TEST_ASSERT_EQUAL(int(Action::Hint), int(unseen.poll(off(in(3000 + UploadWake::HintDelayMs, Phase::Asleep, UploadState::Unknown, 1)))));
    UploadWake waiting;
    waiting.poll(in(0, Phase::Awake, UploadState::Pending)); // The server fails.
    waiting.poll(off(in(2000, Phase::Other, UploadState::Pending)));
    TEST_ASSERT_EQUAL(int(Action::None), int(waiting.poll(off(in(3000, Phase::Asleep, UploadState::Unknown)))));
    TEST_ASSERT_EQUAL(int(Action::Hint), int(waiting.poll(off(in(3000 + UploadWake::HintDelayMs, Phase::Asleep, UploadState::Unknown)))));
}
// A file written in the first seconds, while the start waits for the battery's verdict, is not lost.
void test_a_file_written_before_the_start_is_counted() {
    UploadWake wake;
    auto early = off(in(100, Phase::Asleep, UploadState::Unknown));
    early.sends = true;
    early.settling = true;
    wake.poll(early);
    early.now = 1000;
    early.published = 1;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early)));
    early.settling = false;
    early.now = 2100;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early))); // The start.
    early.now = 2200;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(early)));
    early.now = 2200 + UploadWake::HintDelayMs;
    TEST_ASSERT_EQUAL(int(Action::Hint), int(wake.poll(early)));
}
// No hint below the battery threshold: the Power row it points to would refuse.
void test_no_hint_below_the_battery_threshold() {
    UploadWake wake;
    auto idle = off(in(100, Phase::Asleep, UploadState::Unknown, 0, true, true));
    idle.sends = true;
    wake.poll(idle);
    idle.now = 5000;
    idle.published = 1;
    wake.poll(idle);
    idle.now = 5000 + UploadWake::HintDelayMs;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(idle)));
    idle.low = false; // The charger: the next file is told.
    idle.now = 60000;
    idle.published = 2;
    wake.poll(idle);
    idle.now = 60000 + UploadWake::HintDelayMs;
    TEST_ASSERT_EQUAL(int(Action::Hint), int(wake.poll(idle)));
}
// A module left on that has not reported in this run (the start found the battery low, or it did not answer)
// is woken for a file when sending was on at its last report (Preferences::companionUpload).
void test_a_module_left_on_is_woken_by_what_it_last_reported() {
    UploadWake wake;
    auto low = in(100, Phase::Asleep, UploadState::Unknown, 0, true, true);
    low.sends = true;
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(low)));
    auto written = in(60000, Phase::Asleep, UploadState::Unknown, 1);
    written.sends = true;
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(written)));
    TEST_ASSERT_TRUE(wake.quiet());
}
// Waiting files are tried RetryMs after the user's module was last on, not at once when it goes to its idle
// sleep: the user's own wake counts as a wake.
void test_the_user_s_module_is_not_woken_again_at_its_idle_sleep() {
    UploadWake wake;
    wake.poll(off(in(100, Phase::Asleep, UploadState::Unknown)));
    wake.poll(in(2400000, Phase::Waking, UploadState::Unknown)); // 40 min later: F1.
    wake.poll(in(2401000, Phase::Awake, UploadState::Pending)); // The server fails.
    wake.poll(in(3300000, Phase::Awake, UploadState::Pending));
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(3301000, Phase::Asleep, UploadState::Unknown)))); // Its idle sleep.
    TEST_ASSERT_EQUAL(int(Action::None), int(wake.poll(in(3300000 + UploadWake::RetryMs - 1, Phase::Asleep, UploadState::Unknown))));
    TEST_ASSERT_EQUAL(int(Action::Wake), int(wake.poll(in(3300000 + UploadWake::RetryMs, Phase::Asleep, UploadState::Unknown))));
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
    RUN_TEST(test_the_user_s_module_sets_the_clock);
    RUN_TEST(test_the_clock_is_asked_three_times_at_most);
    RUN_TEST(test_a_clock_the_link_does_not_take_does_not_keep_the_quiet_wake);
    RUN_TEST(test_the_clock_is_asked_at_once_when_the_module_gets_the_time);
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
    RUN_TEST(test_sending_is_kept_as_the_module_last_reported_it);
    RUN_TEST(test_a_file_written_while_the_module_is_off_is_told_once);
    RUN_TEST(test_the_hint_follows_the_state_reported_in_this_run);
    RUN_TEST(test_no_hint_when_the_module_does_not_send_files);
    RUN_TEST(test_the_hint_is_dropped_when_the_user_turns_the_module_on);
    RUN_TEST(test_the_send_files_row);
    RUN_TEST(test_files_the_module_had_not_sent_are_told_when_it_is_turned_off);
    RUN_TEST(test_a_file_written_before_the_start_is_counted);
    RUN_TEST(test_no_hint_below_the_battery_threshold);
    RUN_TEST(test_a_module_left_on_is_woken_by_what_it_last_reported);
    RUN_TEST(test_the_user_s_module_is_not_woken_again_at_its_idle_sleep);
    return UNITY_END();
}
