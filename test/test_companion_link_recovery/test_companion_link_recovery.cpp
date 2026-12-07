// The link's restarts after the Wireless Module stopped answering (include/openosc/companion/link_recovery.hpp,
// GitHub #363): a Status or an Exchange that expires while the link is on restarts it, up to Attempts times,
// and the restarts come back after StableMs of answers. A Clock that expires restarts it too: the instrument
// asks for the time in the background (bve#443, fork #55), and an expiry that ended the link would put the
// user's module out of reach until Power is pressed again. Other commands end the link as before.
#include "openosc/companion/link_recovery.hpp"
#include <initializer_list>
#include <unity.h>

using namespace openosc::companion;

void setUp() {}
void tearDown() {}

namespace {
void test_a_status_or_an_exchange_that_expires_restarts_the_link() {
    for (auto command : {Command::Status, Command::Exchange}) {
        LinkRecovery recovery;
        TEST_ASSERT_TRUE(recovery.expired(command, 1000));
        TEST_ASSERT_TRUE(recovery.restarting());
        TEST_ASSERT_EQUAL_UINT(1, recovery.used());
    }
}
void test_a_clock_that_expires_restarts_the_link() {
    LinkRecovery recovery;
    TEST_ASSERT_TRUE(recovery.expired(Command::Clock, 1000));
    TEST_ASSERT_TRUE(recovery.restarting());
    TEST_ASSERT_EQUAL_UINT(1, recovery.used());
}
void test_other_commands_end_the_link() {
    for (auto command : {Command::Mode, Command::Scan, Command::Join, Command::Idle, Command::Sleep}) {
        LinkRecovery recovery;
        TEST_ASSERT_FALSE(recovery.expired(command, 1000));
        TEST_ASSERT_FALSE(recovery.restarting());
        TEST_ASSERT_EQUAL_UINT(0, recovery.used());
    }
}
void test_no_restart_is_left_after_its_attempts() {
    LinkRecovery recovery;
    for (unsigned i = 0; i < LinkRecovery::Attempts; ++i) TEST_ASSERT_TRUE(recovery.expired(Command::Clock, 1000 + i));
    TEST_ASSERT_FALSE(recovery.expired(Command::Clock, 2000));
    TEST_ASSERT_FALSE(recovery.expired(Command::Status, 2000));
    TEST_ASSERT_FALSE(recovery.restarting());
}
void test_the_restarts_come_back_after_stable_answers() {
    LinkRecovery recovery;
    for (unsigned i = 0; i < LinkRecovery::Attempts; ++i) recovery.expired(Command::Status, 1000);
    recovery.replied(1000 + LinkRecovery::StableMs - 1);
    TEST_ASSERT_FALSE(recovery.expired(Command::Status, 1000 + LinkRecovery::StableMs - 1));
    recovery.replied(1000 + LinkRecovery::StableMs);
    TEST_ASSERT_TRUE(recovery.expired(Command::Status, 1000 + LinkRecovery::StableMs));
}
} // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_status_or_an_exchange_that_expires_restarts_the_link);
    RUN_TEST(test_a_clock_that_expires_restarts_the_link);
    RUN_TEST(test_other_commands_end_the_link);
    RUN_TEST(test_no_restart_is_left_after_its_attempts);
    RUN_TEST(test_the_restarts_come_back_after_stable_answers);
    return UNITY_END();
}
