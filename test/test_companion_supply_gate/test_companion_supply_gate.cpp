// The companion's supply from the cell (include/openosc/companion/supply_gate.hpp, fork #22): under MinimumMv
// it is too low for the companion, and it stays so until the cell is back at MinimumMv + HysteresisMv; a level
// not measured yet changes nothing. MinimumMv is provisional until measured on the instrument.
#include "openosc/companion/supply_gate.hpp"
#include <unity.h>

using openosc::companion::SupplyGate;

void setUp() {}
void tearDown() {}

void test_not_low_before_a_level() {
    SupplyGate gate;
    TEST_ASSERT_FALSE(gate.update(false, 0));
    TEST_ASSERT_FALSE(gate.low());
}

void test_low_under_minimum() {
    SupplyGate gate;
    TEST_ASSERT_FALSE(gate.update(true, SupplyGate::MinimumMv));
    TEST_ASSERT_TRUE(gate.update(true, SupplyGate::MinimumMv - 1));
    TEST_ASSERT_TRUE(gate.low());
}

void test_back_only_past_the_hysteresis() {
    SupplyGate gate;
    gate.update(true, SupplyGate::MinimumMv - 100);
    TEST_ASSERT_TRUE(gate.update(true, SupplyGate::MinimumMv));
    TEST_ASSERT_TRUE(gate.update(true, SupplyGate::MinimumMv + SupplyGate::HysteresisMv - 1));
    TEST_ASSERT_FALSE(gate.update(true, SupplyGate::MinimumMv + SupplyGate::HysteresisMv));
    TEST_ASSERT_FALSE(gate.update(true, SupplyGate::MinimumMv));
}

void test_unmeasured_level_keeps_the_verdict() {
    SupplyGate gate;
    gate.update(true, SupplyGate::MinimumMv - 100);
    TEST_ASSERT_TRUE(gate.update(false, 4200));
    gate.update(true, 4200);
    TEST_ASSERT_FALSE(gate.update(false, 0));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_not_low_before_a_level);
    RUN_TEST(test_low_under_minimum);
    RUN_TEST(test_back_only_past_the_hysteresis);
    RUN_TEST(test_unmeasured_level_keeps_the_verdict);
    return UNITY_END();
}
