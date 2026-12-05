// The Wi-Fi mode the companion restores when Power wakes it (include/openosc/companion/wifi_mode.hpp,
// GitHub #422): the user's saved choice, Off for a value no firmware writes. Station without a saved network
// is Network::mode's own refusal on the ESP32-C3 (it stays Off), checked on the device.
#include "openosc/companion/wifi_mode.hpp"
#include <cstdint>
#include <unity.h>

using namespace openosc::companion;

void setUp() {}
void tearDown() {}

namespace {
void test_saved_modes_come_back() {
    TEST_ASSERT_EQUAL(int(Mode::Station), int(restoredMode(uint8_t(Mode::Station))));
    TEST_ASSERT_EQUAL(int(Mode::AccessPoint), int(restoredMode(uint8_t(Mode::AccessPoint))));
}
// An intentional Off stays Off.
void test_off_stays_off() {
    TEST_ASSERT_EQUAL(int(Mode::Off), int(restoredMode(uint8_t(Mode::Off))));
}
// A value no firmware writes (a damaged or future key): Off.
void test_unknown_values_are_off() {
    TEST_ASSERT_EQUAL(int(Mode::Off), int(restoredMode(uint8_t(Mode::AccessPoint) + 1)));
    TEST_ASSERT_EQUAL(int(Mode::Off), int(restoredMode(0xff)));
}
} // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_saved_modes_come_back);
    RUN_TEST(test_off_stays_off);
    RUN_TEST(test_unknown_values_are_off);
    return UNITY_END();
}
