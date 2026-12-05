// The Wi-Fi mode the companion restores when the instrument wakes it (include/openosc/companion/wifi_mode.hpp,
// GitHub #422): the user's saved choice, Off for anything it cannot run.
#include "openosc/companion/wifi_mode.hpp"
#include <cstdint>
#include <unity.h>

using namespace openosc::companion;

void setUp() {}
void tearDown() {}

namespace {
void test_saved_modes_come_back() {
    TEST_ASSERT_EQUAL(int(Mode::Station), int(restoredMode(uint8_t(Mode::Station), true)));
    TEST_ASSERT_EQUAL(int(Mode::AccessPoint), int(restoredMode(uint8_t(Mode::AccessPoint), true)));
    TEST_ASSERT_EQUAL(int(Mode::AccessPoint), int(restoredMode(uint8_t(Mode::AccessPoint), false)));
}
// An intentional Off stays Off, with or without a saved network.
void test_off_stays_off() {
    TEST_ASSERT_EQUAL(int(Mode::Off), int(restoredMode(uint8_t(Mode::Off), true)));
    TEST_ASSERT_EQUAL(int(Mode::Off), int(restoredMode(uint8_t(Mode::Off), false)));
}
// Station needs the saved network (Network::mode refuses it otherwise): no radio the user did not choose.
void test_station_without_a_network_is_off() {
    TEST_ASSERT_EQUAL(int(Mode::Off), int(restoredMode(uint8_t(Mode::Station), false)));
}
// A value no firmware writes (a damaged or future key): Off.
void test_unknown_values_are_off() {
    TEST_ASSERT_EQUAL(int(Mode::Off), int(restoredMode(uint8_t(Mode::AccessPoint) + 1, true)));
    TEST_ASSERT_EQUAL(int(Mode::Off), int(restoredMode(0xff, true)));
}
} // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_saved_modes_come_back);
    RUN_TEST(test_off_stays_off);
    RUN_TEST(test_station_without_a_network_is_off);
    RUN_TEST(test_unknown_values_are_off);
    return UNITY_END();
}
