// The DMM session's range settling (src/measurement/dmm/session.cpp, RangeSettle; GitHub #151): the chip's
// first reading after an AUTO range change is not shown, counted or integrated. Packets as the controller
// sends them (decoder.cpp); the ranges used (4, 3 and 2 decimals of V DC and A DC) exist on both models.
#include "openosc/measurement/dmm/packet.hpp"
#include "openosc/measurement/dmm/session.hpp"
#include "openosc/measurement/dmm/voltage_warning.hpp"
#include <unity.h>

using namespace openosc;
using namespace openosc::dmm;

namespace {
constexpr uint64_t Ms = 1000;
uint8_t segment(char c) { // Decoder::character's patterns.
    switch (c) {
    case '0': return 0xeb; case '1': return 0x0a; case '2': return 0xad; case '3': return 0x8f;
    case '4': return 0x4e; case '5': return 0xc7; case '6': return 0xe7; case '7': return 0x8a;
    case '8': return 0xef; case '9': return 0xcf; case 'L': return 0x61; case '-': return 0x24;
    default: return 0; // ' ': blank.
    }
}
struct Bytes { uint8_t data[Packet::Bytes]{0xff}; };
// A DC packet. text: the five digit positions, left to right (' ' blank), a '.' before the digit that
// carries the point (bit 4); its place sets the decimals and so the range. unit: 'V', 'A' or 'm' (mV).
Bytes packet(const char *text, char unit, RangeMode range) {
    Bytes b;
    auto *p = b.data + 1;
    unsigned position = 5;
    bool point = false;
    for (const char *c = text; *c; ++c) {
        if (*c == '.') { point = true; continue; }
        TEST_ASSERT_TRUE(position > 0);
        p[--position] = uint8_t(segment(*c) | (point ? 0x10 : 0));
        point = false;
    }
    TEST_ASSERT_EQUAL_UINT(0, position);
    p[10] = uint8_t(0x10 | (range == RangeMode::Auto ? 0x04 : 0x08)); // DC; AUTO or MANUAL.
    p[15] = unit == 'A' ? 0x01 : unit == 'm' ? 0x0a : 0x02; // A; m and V; V.
    b.data[17] = Packet::checksum(b.data);
    return b;
}
void feed(Session &session, const char *text, char unit, RangeMode range, uint64_t us) {
    const auto b = packet(text, unit, range);
    TEST_ASSERT_TRUE(session.accept(b.data, sizeof b.data, us));
}
void volts(Session &s, const char *text, uint64_t us, RangeMode range = RangeMode::Auto) { feed(s, text, 'V', range, us); }
void amps(Session &s, const char *text, uint64_t us, RangeMode range = RangeMode::Auto) { feed(s, text, 'A', range, us); }
} // namespace

void setUp() {}
void tearDown() {}

// The bench case of #151: stepping 2.2 -> 4.5 V across the 2.5 V range, the first reading in the next
// range carries the old digits at the new scale (23.03 V).
void test_auto_range_change_drops_the_false_reading() {
    Session s;
    volts(s, "2.2000", 0);
    volts(s, "23.030", 500 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 23.03, s.latest().primary.si); // The raw stream keeps it.
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 2.2, s.live().primary.si);
    TEST_ASSERT_EQUAL_UINT64(1, s.statistics().count());
    volts(s, " 4.500", 1000 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 4.5, s.live().primary.si);
    TEST_ASSERT_EQUAL_UINT64(2, s.statistics().count());
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 4.5, s.statistics().maximum());
}
// The switching reading sometimes comes flagged MANUAL (2 of 20 switches): AUTO before it counts.
void test_switching_reading_flagged_manual_is_dropped() {
    Session s;
    volts(s, "2.2000", 0);
    volts(s, "23.030", 500 * Ms, RangeMode::Manual);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 2.2, s.live().primary.si);
    TEST_ASSERT_EQUAL_UINT64(1, s.statistics().count());
    volts(s, " 4.500", 1000 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 4.5, s.live().primary.si);
}
void test_manual_range_change_is_shown_at_once() {
    Session s;
    volts(s, "2.2000", 0, RangeMode::Manual);
    volts(s, "12.000", 500 * Ms, RangeMode::Manual);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 12, s.live().primary.si);
    TEST_ASSERT_EQUAL_UINT64(2, s.statistics().count());
}
// A signal that keeps the chip switching shows its readings rather than freezing on an old one.
void test_never_two_readings_dropped_in_a_row() {
    Session s;
    volts(s, "2.2000", 0);
    volts(s, "23.030", 500 * Ms);  // Dropped.
    volts(s, "230.30", 1000 * Ms); // Another range, but the one before was dropped: shown.
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 230.3, s.live().primary.si);
    volts(s, " 4.500", 1500 * Ms); // Dropped again.
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 230.3, s.live().primary.si);
    TEST_ASSERT_EQUAL_UINT64(2, s.statistics().count());
}
void test_overload_is_always_shown() {
    Session s;
    volts(s, "2.2000", 0);
    volts(s, " 0.L  ", 500 * Ms); // OL in the next range (3 decimals).
    TEST_ASSERT_EQUAL(DataStatus::Overload, s.live().primary.status);
    volts(s, " 4.500", 1000 * Ms); // The range the overload told: no change.
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 4.5, s.live().primary.si);
    TEST_ASSERT_EQUAL_UINT64(2, s.statistics().count());
}
// A placeholder says nothing of the range: it passes, and the first number after it in another range
// is still the switching one.
void test_placeholder_passes_and_the_next_number_is_dropped() {
    Session s;
    volts(s, "2.2000", 0);
    volts(s, " --.--", 500 * Ms);
    TEST_ASSERT_EQUAL(DataStatus::NoReading, s.live().primary.status);
    volts(s, " 4.500", 1000 * Ms);
    TEST_ASSERT_EQUAL(DataStatus::NoReading, s.live().primary.status);
    volts(s, " 4.510", 1500 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 4.51, s.live().primary.si);
    TEST_ASSERT_EQUAL_UINT64(2, s.statistics().count());
}
void test_manual_hold_drops_the_false_reading_too() {
    Session s;
    volts(s, "2.2000", 0);
    TEST_ASSERT_TRUE(s.hold(true));
    volts(s, "23.030", 500 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 2.2, s.live().primary.si);
    volts(s, " 4.500", 1000 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 4.5, s.live().primary.si);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 2.2, s.displayed().primary.si); // The HOLD's own reading stays.
}
void test_first_reading_of_another_function_is_shown() {
    Session s;
    volts(s, "23.030", 0);
    amps(s, "1.0000", 500 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1, s.live().primary.si);
    TEST_ASSERT_EQUAL(Quantity::Current, s.live().primary.quantity);
}
// bve's packets in the #151 review: 1.0000 A, then a false 9.900 A 500 ms later in the next range. The
// trapezoid over them would add (1 + 9.9) / 2 * 0.5 = 2.725 C; the run ends there instead.
void charge_after_false_reading(bool hold) {
    Session s;
    amps(s, "1.0000", 0);
    if (hold) TEST_ASSERT_TRUE(s.hold(true));
    amps(s, " 9.900", 500 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0, s.charge().coulombs());
    amps(s, " 9.910", 1000 * Ms); // A new run starts here.
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0, s.charge().coulombs());
    amps(s, " 9.910", 1500 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-6, 9.91 * 0.5, s.charge().coulombs());
}
void test_charge_skips_the_false_reading() { charge_after_false_reading(false); }
void test_charge_skips_the_false_reading_under_hold() { charge_after_false_reading(true); }
// HOLD on before the current function is selected: the session's function stays V while held, the
// range settle follows the packets' own function, so the first A reading is no range change.
void test_charge_skips_the_false_reading_with_hold_before_the_function() {
    Session s;
    volts(s, "2.2000", 0);
    TEST_ASSERT_TRUE(s.hold(true));
    amps(s, "1.0000", 100 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1, s.live().primary.si);
    amps(s, " 9.900", 600 * Ms);
    amps(s, " 9.910", 1100 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0, s.charge().coulombs());
}
// Readings before an expiry are stale (an activation, a resume): the chip's switch, if any, was not seen,
// so the first reading after it is no range change to judge.
void test_expire_forgets_the_range() {
    Session s;
    volts(s, "2.2000", 0);
    s.expire(10000 * Ms);
    volts(s, " 4.500", 10100 * Ms);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 4.5, s.live().primary.si);
}
// The DMM trend's windows (bve#516): 10 s .. 1 h, then 3, 6, 12 and 24 h; beyond the last, the last.
void test_trend_windows_reach_24_hours() {
    Session s;
    TEST_ASSERT_TRUE(s.trendSpan(11));
    TEST_ASSERT_EQUAL_UINT(11, s.history().span());
    TEST_ASSERT_EQUAL_UINT64(86400ull * 1000000, s.history().spanUs());
    TEST_ASSERT_FALSE(s.trendSpan(12));
    TEST_ASSERT_EQUAL_UINT(11, s.history().span());
}
namespace {
unsigned filledColumns(const Session &s) {
    unsigned filled = 0;
    History::Column column;
    for (unsigned index = 0; index < History::Columns; ++index) filled += s.history().column(index, 0, column);
    return filled;
}
// 2.5 h of one reading a 45 s column of the 3 h window.
void twoAndAHalfHours(Session &s) {
    TEST_ASSERT_TRUE(s.trendSpan(8));
    for (uint64_t k = 0; k < 200; ++k) volts(s, "1.0000", k * 45000 * Ms);
}
} // namespace
// One Down press used to re-bucket the 240 columns to the shorter window and drop every older reading
// (bve#515): a longer window again showed only what came after. Going shorter, the caller lends a History
// that keeps the longer window; back to it, all of it is shown again, and the memory is given back.
void test_a_shorter_trend_window_keeps_the_longer_one() {
    Session s;
    twoAndAHalfHours(s);
    const unsigned before = filledColumns(s);
    TEST_ASSERT_EQUAL_UINT(200, before);
    History spare;
    TEST_ASSERT_TRUE(s.trendKeepWanted(5));
    TEST_ASSERT_TRUE(s.trendSpan(5, &spare)); // 10 min: only its last 10 min are re-bucketed here.
    TEST_ASSERT_NULL(s.releasedTrend());
    // 1 h, still shorter than the kept window: its older columns fill in, each 45 s column a flat step
    // over three 15 s ones, so the whole hour; from the 10 min window alone, only its last 40 columns.
    TEST_ASSERT_TRUE(s.trendSpan(7));
    TEST_ASSERT_EQUAL_UINT(History::Columns, filledColumns(s));
    TEST_ASSERT_TRUE(s.trendSpan(8)); // Back to 3 h: all of it.
    TEST_ASSERT_EQUAL_UINT(before, filledColumns(s));
    TEST_ASSERT_EQUAL_PTR(&spare, s.releasedTrend());
    TEST_ASSERT_NULL(s.releasedTrend());
}
// A statistics reset drops the trend and the kept window with it; the caller gets its memory back.
void test_a_reset_drops_the_kept_window() {
    Session s;
    twoAndAHalfHours(s);
    History spare;
    TEST_ASSERT_TRUE(s.trendSpan(5, &spare));
    s.resetStatistics();
    TEST_ASSERT_EQUAL_PTR(&spare, s.releasedTrend());
    TEST_ASSERT_TRUE(s.history().empty());
    TEST_ASSERT_FALSE(s.trendKeepWanted(2)); // Nothing to keep.
}
// The high-voltage warning follows probes(): 22 V DC stepping to 45 V gives a false 230 V first (the old
// digits at the 250 V range's scale), above the 60 V threshold; it must not flash the warning.
void test_voltage_warning_ignores_the_false_reading() {
    Session s;
    VoltageWarningState warning;
    const VoltageWarning settings; // 60 V DC.
    volts(s, "22.000", 0);
    TEST_ASSERT_FALSE(warning.update(settings, s.probes()));
    volts(s, "230.00", 500 * Ms);
    TEST_ASSERT_TRUE(settings.warns(s.latest(), false)); // The raw packet would.
    TEST_ASSERT_FALSE(warning.update(settings, s.probes()));
    volts(s, " 45.00", 1000 * Ms);
    TEST_ASSERT_FALSE(warning.update(settings, s.probes()));
}
// A thermocouple's live() is a temperature, which never warns; the jack still carries the chip's
// millivolts, and an overload there is an unknown voltage on it (VoltageWarning::warns).
void test_voltage_warning_on_a_thermocouple_follows_the_millivolts() {
    Session s;
    s.thermocouple(true, 0);
    VoltageWarningState warning;
    const VoltageWarning settings;
    feed(s, " 0.L  ", 'm', RangeMode::Auto, 100 * Ms);
    TEST_ASSERT_EQUAL(Quantity::Temperature, s.live().primary.quantity);
    TEST_ASSERT_TRUE(warning.update(settings, s.probes()));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_auto_range_change_drops_the_false_reading);
    RUN_TEST(test_switching_reading_flagged_manual_is_dropped);
    RUN_TEST(test_manual_range_change_is_shown_at_once);
    RUN_TEST(test_never_two_readings_dropped_in_a_row);
    RUN_TEST(test_overload_is_always_shown);
    RUN_TEST(test_placeholder_passes_and_the_next_number_is_dropped);
    RUN_TEST(test_manual_hold_drops_the_false_reading_too);
    RUN_TEST(test_first_reading_of_another_function_is_shown);
    RUN_TEST(test_charge_skips_the_false_reading);
    RUN_TEST(test_charge_skips_the_false_reading_under_hold);
    RUN_TEST(test_charge_skips_the_false_reading_with_hold_before_the_function);
    RUN_TEST(test_expire_forgets_the_range);
    RUN_TEST(test_trend_windows_reach_24_hours);
    RUN_TEST(test_a_shorter_trend_window_keeps_the_longer_one);
    RUN_TEST(test_a_reset_drops_the_kept_window);
    RUN_TEST(test_voltage_warning_ignores_the_false_reading);
    RUN_TEST(test_voltage_warning_on_a_thermocouple_follows_the_millivolts);
    return UNITY_END();
}
