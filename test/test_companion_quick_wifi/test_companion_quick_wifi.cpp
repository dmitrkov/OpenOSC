// The panels' Wi-Fi mode key (include/openosc/companion/quick_wifi.hpp, fork #6): Station and Access Point in
// turn, never Off (the power key turns Wi-Fi off); Station skipped once the companion refused it for want of a
// saved network.
#include "openosc/companion/quick_wifi.hpp"
#include <unity.h>

using namespace openosc::companion;

void setUp() {}
void tearDown() {}

namespace {
void test_station_and_access_point_in_turn() {
    TEST_ASSERT_EQUAL(int(Mode::AccessPoint), int(nextMode(Mode::Station, false)));
    TEST_ASSERT_EQUAL(int(Mode::Station), int(nextMode(Mode::AccessPoint, false)));
}
// A saved Off (from the Wireless Module menu): the key turns Wi-Fi on, as Station.
void test_from_off() {
    TEST_ASSERT_EQUAL(int(Mode::Station), int(nextMode(Mode::Off, false)));
}
// No saved network (Result::NoSavedNetwork): Access Point only, not a Station it refuses again.
void test_without_a_network() {
    TEST_ASSERT_EQUAL(int(Mode::AccessPoint), int(nextMode(Mode::Off, true)));
    TEST_ASSERT_EQUAL(int(Mode::AccessPoint), int(nextMode(Mode::AccessPoint, true)));
}
} // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_station_and_access_point_in_turn);
    RUN_TEST(test_from_off);
    RUN_TEST(test_without_a_network);
    return UNITY_END();
}
