// "Sleep when idle" and "Stay awake while charging" (fork #14) in the module's one NVS byte `idle`: the
// minutes (protocol IdleMinutes) and the flag IdleAwakeCharging; the instrument keeps the module awake on
// external power when the flag is set.
#include "openosc/companion/protocol.hpp"
#include <unity.h>

using namespace openosc::companion;

void setUp() {}
void tearDown() {}

void test_idle_values_take_the_flag_with_any_valid_minutes() {
    for (auto minutes : IdleMinutes) {
        TEST_ASSERT_TRUE(idleValid(minutes));
        TEST_ASSERT_TRUE(idleValid(uint8_t(minutes | IdleAwakeCharging)));
        TEST_ASSERT_EQUAL(minutes, idleMinutes(uint8_t(minutes | IdleAwakeCharging)));
        TEST_ASSERT_EQUAL(minutes, idleMinutes(minutes));
    }
    TEST_ASSERT_FALSE(idleValid(2));
    TEST_ASSERT_FALSE(idleValid(uint8_t(2 | IdleAwakeCharging)));
    TEST_ASSERT_FALSE(idleValid(0x40 | 15)); // Only the one flag bit.
    TEST_ASSERT_FALSE(idleValid(UINT8_MAX)); // The web form's "Keep current".
}
// UINT8_MAX keeps that part, as the web form's "Keep current".
void test_idle_with_changes_one_part_and_keeps_the_other() {
    const uint8_t charging15 = uint8_t(15 | IdleAwakeCharging);
    TEST_ASSERT_EQUAL(5 | IdleAwakeCharging, idleWith(charging15, 5, UINT8_MAX));
    TEST_ASSERT_EQUAL(15, idleWith(charging15, UINT8_MAX, 0));
    TEST_ASSERT_EQUAL(30 | IdleAwakeCharging, idleWith(30, UINT8_MAX, 1));
    TEST_ASSERT_EQUAL(1, idleWith(30, 1, 0));
    TEST_ASSERT_EQUAL(charging15, idleWith(charging15, UINT8_MAX, UINT8_MAX));
}
void test_awake_only_on_external_power_with_the_flag() {
    TEST_ASSERT_TRUE(awakeWhileCharging(true, uint8_t(15 | IdleAwakeCharging)));
    TEST_ASSERT_TRUE(awakeWhileCharging(true, IdleAwakeCharging)); // "Never" sleeps anyway: harmless.
    TEST_ASSERT_FALSE(awakeWhileCharging(false, uint8_t(15 | IdleAwakeCharging)));
    TEST_ASSERT_FALSE(awakeWhileCharging(true, 15));
    TEST_ASSERT_FALSE(awakeWhileCharging(false, 0));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_idle_values_take_the_flag_with_any_valid_minutes);
    RUN_TEST(test_idle_with_changes_one_part_and_keeps_the_other);
    RUN_TEST(test_awake_only_on_external_power_with_the_flag);
    return UNITY_END();
}
