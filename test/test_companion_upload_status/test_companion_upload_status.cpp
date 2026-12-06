// The Wireless Module's upload state in Status (fork #29). The idle byte data[3] never has the bits 0x60
// (minutes up to 30, the 0x80 of #14); asked with IncludeUpload, a module that sends files puts its state
// there. An older module leaves them 0: Unknown, so the instrument neither wakes it for files nor offers
// what it cannot store (Stay awake while charging).
#include "openosc/companion/protocol.hpp"
#include <initializer_list>
#include <unity.h>

using namespace openosc::companion;

void setUp() {}
void tearDown() {}

void test_no_idle_byte_uses_the_upload_bits() {
    for (auto minutes : IdleMinutes) {
        TEST_ASSERT_EQUAL(0, minutes & UploadStateMask);
        TEST_ASSERT_EQUAL(0, uint8_t(minutes | IdleAwakeCharging) & UploadStateMask);
    }
    TEST_ASSERT_EQUAL(0, IncludeUpload & (UserActivity | IncludeDevelopment | ReadoutUnprotected | IncludeScpiSession |
                                          IncludeSignalLevels | IncludeWifiSettings));
}
void test_the_state_travels_beside_the_idle_byte() {
    const uint8_t idle = uint8_t(15 | IdleAwakeCharging);
    for (auto state : {UploadState::Off, UploadState::Empty, UploadState::Pending}) {
        const uint8_t wire = withUploadState(idle, state);
        TEST_ASSERT_EQUAL(int(state), int(uploadState(wire)));
        TEST_ASSERT_EQUAL(idle, idleOf(wire)); // The minutes and the flag as stored.
        TEST_ASSERT_TRUE(idleValid(idleOf(wire)));
    }
}
void test_an_older_module_is_unknown() {
    TEST_ASSERT_EQUAL(int(UploadState::Unknown), int(uploadState(15)));
    TEST_ASSERT_EQUAL(int(UploadState::Unknown), int(uploadState(uint8_t(30 | IdleAwakeCharging))));
    TEST_ASSERT_FALSE(uploadEnabled(UploadState::Unknown));
    TEST_ASSERT_FALSE(uploadEnabled(UploadState::Off));
    TEST_ASSERT_TRUE(uploadEnabled(UploadState::Empty));
    TEST_ASSERT_TRUE(uploadEnabled(UploadState::Pending));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_no_idle_byte_uses_the_upload_bits);
    RUN_TEST(test_the_state_travels_beside_the_idle_byte);
    RUN_TEST(test_an_older_module_is_unknown);
    return UNITY_END();
}
