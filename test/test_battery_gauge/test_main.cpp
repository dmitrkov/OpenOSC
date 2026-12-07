// Battery gauge cutoff (include/openosc/power/battery.hpp): the factory firmware's 3.40 V.
// - percent reads 0 % at 3.40 V and above it just over;
// - 3.40 V and over never makes the battery low; under it for LowWindows windows does, PC9 high or not;
// - the display shows the 100 % (TopMv) and 4.20 V boundaries at once; a no-cell window breaks the runs.
#include "openosc/power/battery.hpp"
#include <unity.h>

using openosc::power::BatteryGauge;
using openosc::power::LowBatteryPolicy;

namespace {
// The ADC code whose window average converts to `mv` on the factory scale (5000 mV per 4166 codes).
uint16_t code(uint32_t mv) { return uint16_t((mv * 4166 + 4999) / 5000); }

void feedCode(BatteryGauge &gauge, uint16_t raw, unsigned windows) {
    for (unsigned i = 0; i < windows * BatteryGauge::Window; ++i) gauge.sample(raw);
}
void feed(BatteryGauge &gauge, uint32_t mv, unsigned windows) { feedCode(gauge, code(mv), windows); }
void pins(BatteryGauge &gauge, bool external, bool chargeStatusHigh) {
    for (int i = 0; i < 11; ++i) gauge.digital(external, chargeStatusHigh);
}
BatteryGauge onBattery() {
    BatteryGauge gauge;
    for (int i = 0; i < 11; ++i) gauge.digital(false, false);
    return gauge;
}
}

void setUp() {}
void tearDown() {}

void test_percent_zero_at_cutoff() {
    TEST_ASSERT_EQUAL_UINT8(0, BatteryGauge::percent(3400));
    TEST_ASSERT_EQUAL_UINT8(0, BatteryGauge::percent(3300));
    TEST_ASSERT_GREATER_THAN_UINT8(0, BatteryGauge::percent(3450));
    TEST_ASSERT_EQUAL_UINT8(25, BatteryGauge::percent(3550));
    TEST_ASSERT_EQUAL_UINT8(52, BatteryGauge::percent(3750));
    TEST_ASSERT_EQUAL_UINT8(98, BatteryGauge::percent(4100));
    TEST_ASSERT_EQUAL_UINT8(100, BatteryGauge::percent(BatteryGauge::TopMv));
    TEST_ASSERT_EQUAL_UINT8(100, BatteryGauge::percent(4200));
}

void test_not_low_at_cutoff() {
    auto gauge = onBattery();
    feed(gauge, 3420, 10);
    TEST_ASSERT_TRUE(gauge.state().valid);
    TEST_ASSERT_FALSE(gauge.state().low);
    feed(gauge, 3401, 10);
    TEST_ASSERT_FALSE(gauge.state().low);
}

void test_low_under_cutoff() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_FALSE(gauge.state().low);
    feed(gauge, 3380, 1);
    TEST_ASSERT_TRUE(gauge.state().low);
}

// PC9 stuck high on battery (GitHub #23, PC11 high as when full): the cell still runs down to a power-off.
void test_low_with_pc9_high() {
    BatteryGauge gauge;
    for (int i = 0; i < 11; ++i) gauge.digital(true, true);
    feed(gauge, 3600, 2);
    TEST_ASSERT_FALSE(gauge.state().low);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    TEST_ASSERT_TRUE(gauge.state().low);
    LowBatteryPolicy policy;
    const auto first = policy.poll(gauge.state(), 1000);
    TEST_ASSERT_TRUE(first.warning);
    TEST_ASSERT_FALSE(first.powerOff);
    TEST_ASSERT_TRUE(policy.poll(gauge.state(), 21000).powerOff);
    feed(gauge, 3450, BatteryGauge::LowWindows);
    TEST_ASSERT_FALSE(gauge.state().low);
}

// A PC9 edge starts the verdict over: the windows before it don't count.
void test_pc9_edge_restarts_verdict() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows - 1);
    for (int i = 0; i < 11; ++i) gauge.digital(true, true);
    feed(gauge, 3380, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_FALSE(gauge.state().low);
    feed(gauge, 3380, 1);
    TEST_ASSERT_TRUE(gauge.state().low);
}

// Charging (PC9 high, PC11 low): a flat cell on precharge is never low, and a plug-in ends a countdown.
void test_charging_never_low() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    TEST_ASSERT_TRUE(gauge.state().low);
    for (int i = 0; i < 11; ++i) gauge.digital(true, false);
    feed(gauge, 3380, 1);
    TEST_ASSERT_FALSE(gauge.state().low);
    feed(gauge, 3200, 10);
    TEST_ASSERT_FALSE(gauge.state().low);
}

// Charging shows under 100 % until PC11 says full.
void test_charging_not_full() {
    BatteryGauge gauge;
    for (int i = 0; i < 11; ++i) gauge.digital(true, false);
    feed(gauge, 4150, 2);
    TEST_ASSERT_EQUAL_UINT8(99, gauge.state().percent);
    for (int i = 0; i < 11; ++i) gauge.digital(true, true);
    feed(gauge, 4150, 2);
    TEST_ASSERT_EQUAL_UINT8(100, gauge.state().percent);
}

// PC9 high with no cell on PC4: never low; a sag under NoCellMv keeps a verdict already made.
void test_no_cell_reading_skipped() {
    BatteryGauge gauge;
    for (int i = 0; i < 11; ++i) gauge.digital(true, true);
    feed(gauge, BatteryGauge::NoCellMv - 200, 4 * BatteryGauge::LowWindows);
    TEST_ASSERT_FALSE(gauge.state().low);
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    TEST_ASSERT_TRUE(gauge.state().low);
    feed(gauge, BatteryGauge::NoCellMv - 200, 1);
    TEST_ASSERT_TRUE(gauge.state().low);
}

// PC9 stuck high: a charger shows only on the charge status pin, and still ends a countdown at once.
void test_charger_with_pc9_stuck_clears_at_once() {
    BatteryGauge gauge;
    for (int i = 0; i < 11; ++i) gauge.digital(true, true);
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    TEST_ASSERT_TRUE(gauge.state().low);
    for (int i = 0; i < 11; ++i) gauge.digital(true, false);
    TEST_ASSERT_FALSE(gauge.state().low);
    LowBatteryPolicy policy;
    TEST_ASSERT_FALSE(policy.poll(gauge.state(), 61000).powerOff);
}

// The factory's 3.40 V or less in ADC codes: 2832 (3398.9 mV) is low, 2833 (3400.1 mV) is not.
void test_cutoff_codes() {
    auto gauge = onBattery();
    feedCode(gauge, 2833, 2 * BatteryGauge::LowWindows);
    TEST_ASSERT_FALSE(gauge.state().low);
    feedCode(gauge, 2832, BatteryGauge::LowWindows);
    TEST_ASSERT_TRUE(gauge.state().low);
}

// A low verdict holds under LowMv + HysteresisMv and clears after LowWindows windows at it.
void test_low_hysteresis() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    feed(gauge, BatteryGauge::LowMv + BatteryGauge::HysteresisMv - 10, 10);
    TEST_ASSERT_TRUE(gauge.state().low);
    feed(gauge, BatteryGauge::LowMv + BatteryGauge::HysteresisMv, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_TRUE(gauge.state().low);
    feed(gauge, BatteryGauge::LowMv + BatteryGauge::HysteresisMv, 1);
    TEST_ASSERT_FALSE(gauge.state().low);
}

// With PC9 low a window under NoCellMv is a cell run down, judged as any other.
void test_under_no_cell_judged_on_battery() {
    auto gauge = onBattery();
    feed(gauge, BatteryGauge::NoCellMv - 100, BatteryGauge::LowWindows);
    TEST_ASSERT_TRUE(gauge.state().low);
}

// Codes above 12 bits are dropped: no window, no level, no verdict.
void test_out_of_range_codes_dropped() {
    auto gauge = onBattery();
    feedCode(gauge, 4096, 10);
    TEST_ASSERT_FALSE(gauge.state().valid);
    TEST_ASSERT_FALSE(gauge.state().low);
}

// A skipped no-cell window ends the runs toward a verdict: low windows around it are not consecutive.
void test_no_cell_window_breaks_runs() {
    BatteryGauge gauge;
    pins(gauge, true, true);
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows - 1);
    feed(gauge, BatteryGauge::NoCellMv - 200, 1);
    feed(gauge, 3380, 1);
    TEST_ASSERT_FALSE(gauge.state().low);
    feed(gauge, 3380, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_TRUE(gauge.state().low);
    // The verdict made survives one sag, and the clearing windows around it are not consecutive either.
    feed(gauge, 3450, BatteryGauge::LowWindows - 1);
    feed(gauge, BatteryGauge::NoCellMv - 200, 1);
    feed(gauge, 3450, 1);
    TEST_ASSERT_TRUE(gauge.state().low);
    feed(gauge, 3450, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_FALSE(gauge.state().low);
}

// A countdown under way (PC9 stuck high) ends when charging starts: the same policy never powers off.
void test_charger_cancels_running_countdown() {
    BatteryGauge gauge;
    pins(gauge, true, true);
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    LowBatteryPolicy policy;
    uint32_t now = 0;
    for (; now < 15000; now += 100) TEST_ASSERT_FALSE(policy.poll(gauge.state(), now).powerOff);
    for (int i = 0; i < 11; ++i, now += 100) {
        gauge.digital(true, false);
        TEST_ASSERT_FALSE(policy.poll(gauge.state(), now).powerOff);
    }
    for (; now < 130000; now += 100) {
        if (now % 2000 == 0) feed(gauge, 3300, 1); // A flat cell on precharge.
        TEST_ASSERT_FALSE(policy.poll(gauge.state(), now).powerOff);
    }
}

// The 100 % boundary (TopMv) shows at once in either direction, as 4.20 V does.
void test_top_boundary_shown() {
    auto gauge = onBattery();
    feed(gauge, 4110, 20);
    TEST_ASSERT_EQUAL_UINT16(4110, gauge.state().millivolts);
    feed(gauge, 4128, 20);
    TEST_ASSERT_GREATER_OR_EQUAL_UINT16(BatteryGauge::TopMv, gauge.state().millivolts);
    TEST_ASSERT_EQUAL_UINT8(100, gauge.state().percent);
    feed(gauge, 4112, 20);
    TEST_ASSERT_LESS_THAN_UINT16(BatteryGauge::TopMv, gauge.state().millivolts);
    TEST_ASSERT_LESS_THAN_UINT8(100, gauge.state().percent);
}

// 4.20 V still shows at once (the full-charge boundary), and inside the deadband nothing moves.
void test_full_boundary_shown() {
    BatteryGauge gauge;
    pins(gauge, true, true);
    feed(gauge, 4190, 20);
    TEST_ASSERT_LESS_THAN_UINT16(BatteryGauge::FullMv, gauge.state().millivolts);
    feed(gauge, BatteryGauge::FullMv, 20);
    TEST_ASSERT_EQUAL_UINT16(BatteryGauge::FullMv, gauge.state().millivolts);
    feed(gauge, 4190, 20);
    TEST_ASSERT_LESS_THAN_UINT16(BatteryGauge::FullMv, gauge.state().millivolts);
    const uint16_t shown = gauge.state().millivolts;
    feed(gauge, 4180, 20);
    TEST_ASSERT_EQUAL_UINT16(shown, gauge.state().millivolts);
}

// The countdown (developer's decision, fork #21): the warning at once, the power-off 20 s later,
// then again every 5 s until the shutdown takes it.
void test_countdown_warns_at_once_and_powers_off_after_20_s() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    LowBatteryPolicy policy;
    const auto first = policy.poll(gauge.state(), 0);
    TEST_ASSERT_TRUE(first.warning);
    TEST_ASSERT_FALSE(first.powerOff);
    TEST_ASSERT_FALSE(policy.poll(gauge.state(), 100).warning);
    TEST_ASSERT_FALSE(policy.poll(gauge.state(), 19999).powerOff);
    TEST_ASSERT_TRUE(policy.poll(gauge.state(), 20000).powerOff);
    TEST_ASSERT_FALSE(policy.poll(gauge.state(), 24999).powerOff);
    TEST_ASSERT_TRUE(policy.poll(gauge.state(), 25000).powerOff);
}
// Under CriticalMv for CriticalWindows consecutive windows: low and critical, before LowWindows.
void test_critical_after_its_windows() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, BatteryGauge::CriticalMv - 50, BatteryGauge::CriticalWindows - 1);
    TEST_ASSERT_FALSE(gauge.state().critical);
    TEST_ASSERT_FALSE(gauge.state().low);
    feed(gauge, BatteryGauge::CriticalMv - 50, 1);
    TEST_ASSERT_TRUE(gauge.state().critical);
    TEST_ASSERT_TRUE(gauge.state().low);
}
// A critical cell powers off at the first poll, without the 20 s warning.
void test_critical_powers_off_at_once() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, BatteryGauge::CriticalMv - 50, BatteryGauge::CriticalWindows);
    LowBatteryPolicy policy;
    const auto first = policy.poll(gauge.state(), 0);
    TEST_ASSERT_TRUE(first.powerOff);
    TEST_ASSERT_FALSE(first.warning);
    TEST_ASSERT_FALSE(policy.poll(gauge.state(), 4999).powerOff);
    TEST_ASSERT_TRUE(policy.poll(gauge.state(), 5000).powerOff);
}
// A countdown under way ends at once when the cell turns critical.
void test_critical_cuts_running_countdown() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    LowBatteryPolicy policy;
    TEST_ASSERT_FALSE(policy.poll(gauge.state(), 0).powerOff);
    feed(gauge, BatteryGauge::CriticalMv - 50, BatteryGauge::CriticalWindows);
    TEST_ASSERT_TRUE(policy.poll(gauge.state(), 4000).powerOff);
}
// At CriticalMv, or with a window over it between, there is no critical verdict.
void test_critical_needs_consecutive_windows_under_it() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, BatteryGauge::CriticalMv, 4 * BatteryGauge::CriticalWindows);
    TEST_ASSERT_FALSE(gauge.state().critical);
    for (int i = 0; i < 4; ++i) {
        feed(gauge, BatteryGauge::CriticalMv - 50, BatteryGauge::CriticalWindows - 1);
        feed(gauge, BatteryGauge::CriticalMv + 50, 1);
    }
    TEST_ASSERT_FALSE(gauge.state().critical);
    TEST_ASSERT_TRUE(gauge.state().low);
}
// Charging ends a critical verdict as it ends a low one; a precharge sag never makes one.
void test_charging_clears_critical() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, BatteryGauge::CriticalMv - 50, BatteryGauge::CriticalWindows);
    TEST_ASSERT_TRUE(gauge.state().critical);
    pins(gauge, true, false);
    TEST_ASSERT_FALSE(gauge.state().critical);
    feed(gauge, BatteryGauge::CriticalMv - 300, 10);
    TEST_ASSERT_FALSE(gauge.state().critical);
    TEST_ASSERT_FALSE(gauge.state().low);
}
// A critical verdict ends with the low one: LowWindows windows at LowMv + HysteresisMv.
void test_critical_clears_with_low() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, BatteryGauge::CriticalMv - 50, BatteryGauge::CriticalWindows);
    feed(gauge, BatteryGauge::LowMv + BatteryGauge::HysteresisMv, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_TRUE(gauge.state().critical);
    feed(gauge, BatteryGauge::LowMv + BatteryGauge::HysteresisMv, 1);
    TEST_ASSERT_FALSE(gauge.state().critical);
    TEST_ASSERT_FALSE(gauge.state().low);
}
// PC9 high with no cell on PC4: a skipped window ends a critical run too, as it ends a low one.
void test_no_cell_window_breaks_critical_run() {
    BatteryGauge gauge;
    pins(gauge, true, true);
    feed(gauge, 3600, 2);
    feed(gauge, BatteryGauge::CriticalMv - 50, BatteryGauge::CriticalWindows - 1);
    feed(gauge, BatteryGauge::NoCellMv - 100, 1);
    feed(gauge, BatteryGauge::CriticalMv - 50, 1);
    TEST_ASSERT_FALSE(gauge.state().critical);
}
// A cell that recovers and runs low again gets the warning again.
void test_warning_again_after_recovery() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    LowBatteryPolicy policy;
    TEST_ASSERT_TRUE(policy.poll(gauge.state(), 0).warning);
    feed(gauge, BatteryGauge::LowMv + BatteryGauge::HysteresisMv, BatteryGauge::LowWindows);
    TEST_ASSERT_FALSE(policy.poll(gauge.state(), 6000).warning);
    feed(gauge, 3380, BatteryGauge::LowWindows);
    const auto again = policy.poll(gauge.state(), 12000);
    TEST_ASSERT_TRUE(again.warning);
    TEST_ASSERT_FALSE(again.powerOff);
}
// The last raw window on the factory scale (the PVD notice reports it): no trim, no filter, 0 before one.
void test_window_millivolts_raw_and_untrimmed() {
    auto gauge = onBattery();
    TEST_ASSERT_EQUAL_UINT16(0, gauge.windowMillivolts());
    gauge.trim(100, 250);
    feed(gauge, 3600, 4);
    feed(gauge, 3380, 1);
    TEST_ASSERT_EQUAL_UINT16(3380, gauge.windowMillivolts());
    TEST_ASSERT_GREATER_THAN_UINT16(3380, gauge.state().millivolts);
}
// The companion's verdict (fork #22): LowWindows windows under CompanionMv, before the low verdict.
void test_companion_low_after_its_windows() {
    auto gauge = onBattery();
    feed(gauge, 3600, 2);
    feed(gauge, BatteryGauge::CompanionMv - 50, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_FALSE(gauge.state().companionLow);
    feed(gauge, BatteryGauge::CompanionMv - 50, 1);
    TEST_ASSERT_TRUE(gauge.state().companionLow);
    TEST_ASSERT_FALSE(gauge.state().low);
}
// A start-up sag of one window never makes it, and the cell above CompanionMv after it keeps the companion.
void test_companion_start_sag_ignored() {
    auto gauge = onBattery();
    feed(gauge, BatteryGauge::CompanionMv - 200, 1);
    feed(gauge, BatteryGauge::CompanionMv + 20, 10);
    TEST_ASSERT_FALSE(gauge.state().companionLow);
}
// It ends after LowWindows windows at CompanionMv + CompanionHysteresisMv or more.
void test_companion_clears_past_its_hysteresis() {
    auto gauge = onBattery();
    feed(gauge, BatteryGauge::CompanionMv - 50, BatteryGauge::LowWindows);
    feed(gauge, BatteryGauge::CompanionMv + BatteryGauge::CompanionHysteresisMv - 10, 10);
    TEST_ASSERT_TRUE(gauge.state().companionLow);
    feed(gauge, BatteryGauge::CompanionMv + BatteryGauge::CompanionHysteresisMv, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_TRUE(gauge.state().companionLow);
    feed(gauge, BatteryGauge::CompanionMv + BatteryGauge::CompanionHysteresisMv, 1);
    TEST_ASSERT_FALSE(gauge.state().companionLow);
}
// On the factory scale, as the low verdict: no display trim moves it.
void test_companion_ignores_trim() {
    const int offsets[] = {-BatteryGauge::TrimOffsetMv, BatteryGauge::TrimOffsetMv};
    for (int offset : offsets) {
        auto gauge = onBattery();
        gauge.trim(0, offset);
        feed(gauge, BatteryGauge::CompanionMv - 50, BatteryGauge::LowWindows);
        TEST_ASSERT_TRUE(gauge.state().companionLow);
        feed(gauge, BatteryGauge::CompanionMv + BatteryGauge::CompanionHysteresisMv + 50, BatteryGauge::LowWindows);
        TEST_ASSERT_FALSE(gauge.state().companionLow);
    }
}
// Unlike the low verdict, charging neither ends nor prevents it: the companion hangs on the cell, and a flat
// cell on precharge cannot power it (also with PC9 stuck high on battery, GitHub #23).
void test_charging_keeps_companion_verdict() {
    auto gauge = onBattery();
    feed(gauge, BatteryGauge::CompanionMv - 50, BatteryGauge::LowWindows);
    TEST_ASSERT_TRUE(gauge.state().companionLow);
    pins(gauge, true, false);
    feed(gauge, BatteryGauge::CompanionMv - 50, 1);
    TEST_ASSERT_TRUE(gauge.state().companionLow);
    TEST_ASSERT_FALSE(gauge.state().low);
    BatteryGauge charging;
    pins(charging, true, false);
    feed(charging, 3200, BatteryGauge::LowWindows);
    TEST_ASSERT_TRUE(charging.state().companionLow);
    feed(charging, BatteryGauge::CompanionMv + BatteryGauge::CompanionHysteresisMv, BatteryGauge::LowWindows);
    TEST_ASSERT_FALSE(charging.state().companionLow);
}
// PC9 high with no cell on PC4 (USB only): no verdict.
void test_no_cell_never_companion_low() {
    BatteryGauge gauge;
    pins(gauge, true, true);
    feed(gauge, BatteryGauge::NoCellMv - 200, 4 * BatteryGauge::LowWindows);
    TEST_ASSERT_FALSE(gauge.state().companionLow);
}
// The instrument's start waits for the companion's verdict before it wakes the companion (fork #52): settled
// once a first window is in and no run under CompanionMv is under way. A good cell: one window, 2 s.
void test_companion_settled_by_a_first_good_window() {
    auto gauge = onBattery();
    TEST_ASSERT_FALSE(gauge.companionSettled());
    feed(gauge, BatteryGauge::CompanionMv + 20, 1);
    TEST_ASSERT_TRUE(gauge.companionSettled());
    TEST_ASSERT_FALSE(gauge.state().companionLow);
}
// A run under CompanionMv is not settled until it ends in the verdict.
void test_companion_not_settled_during_a_run_under_it() {
    auto gauge = onBattery();
    feed(gauge, BatteryGauge::CompanionMv - 50, BatteryGauge::LowWindows - 1);
    TEST_ASSERT_FALSE(gauge.companionSettled());
    TEST_ASSERT_FALSE(gauge.state().companionLow);
    feed(gauge, BatteryGauge::CompanionMv - 50, 1);
    TEST_ASSERT_TRUE(gauge.companionSettled());
    TEST_ASSERT_TRUE(gauge.state().companionLow);
}
// A start-up sag of one window: settled by the window that ends the run, without the verdict.
void test_companion_settled_after_a_start_sag() {
    auto gauge = onBattery();
    feed(gauge, BatteryGauge::CompanionMv - 200, 1);
    TEST_ASSERT_FALSE(gauge.companionSettled());
    feed(gauge, BatteryGauge::CompanionMv + 20, 1);
    TEST_ASSERT_TRUE(gauge.companionSettled());
    TEST_ASSERT_FALSE(gauge.state().companionLow);
}
// USB only, no cell on PC4: nothing to wait for after the first window.
void test_companion_settled_without_a_cell() {
    BatteryGauge gauge;
    pins(gauge, true, true);
    TEST_ASSERT_FALSE(gauge.companionSettled());
    feed(gauge, BatteryGauge::NoCellMv - 200, 1);
    TEST_ASSERT_TRUE(gauge.companionSettled());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_percent_zero_at_cutoff);
    RUN_TEST(test_not_low_at_cutoff);
    RUN_TEST(test_low_under_cutoff);
    RUN_TEST(test_low_with_pc9_high);
    RUN_TEST(test_pc9_edge_restarts_verdict);
    RUN_TEST(test_charging_never_low);
    RUN_TEST(test_charging_not_full);
    RUN_TEST(test_no_cell_reading_skipped);
    RUN_TEST(test_charger_with_pc9_stuck_clears_at_once);
    RUN_TEST(test_cutoff_codes);
    RUN_TEST(test_low_hysteresis);
    RUN_TEST(test_under_no_cell_judged_on_battery);
    RUN_TEST(test_out_of_range_codes_dropped);
    RUN_TEST(test_no_cell_window_breaks_runs);
    RUN_TEST(test_charger_cancels_running_countdown);
    RUN_TEST(test_top_boundary_shown);
    RUN_TEST(test_full_boundary_shown);
    RUN_TEST(test_countdown_warns_at_once_and_powers_off_after_20_s);
    RUN_TEST(test_critical_after_its_windows);
    RUN_TEST(test_critical_powers_off_at_once);
    RUN_TEST(test_critical_cuts_running_countdown);
    RUN_TEST(test_critical_needs_consecutive_windows_under_it);
    RUN_TEST(test_charging_clears_critical);
    RUN_TEST(test_critical_clears_with_low);
    RUN_TEST(test_no_cell_window_breaks_critical_run);
    RUN_TEST(test_warning_again_after_recovery);
    RUN_TEST(test_window_millivolts_raw_and_untrimmed);
    RUN_TEST(test_companion_low_after_its_windows);
    RUN_TEST(test_companion_start_sag_ignored);
    RUN_TEST(test_companion_clears_past_its_hysteresis);
    RUN_TEST(test_companion_ignores_trim);
    RUN_TEST(test_charging_keeps_companion_verdict);
    RUN_TEST(test_no_cell_never_companion_low);
    RUN_TEST(test_companion_settled_by_a_first_good_window);
    RUN_TEST(test_companion_not_settled_during_a_run_under_it);
    RUN_TEST(test_companion_settled_after_a_start_sag);
    RUN_TEST(test_companion_settled_without_a_cell);
    return UNITY_END();
}
