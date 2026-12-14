// A held record is drawn where the next capture puts its zero (TraceMove::heldPosition, issue #501),
// by the rule that places an analog zero on the plot: Axis::base. Analyze -> Center channels in HOLD
// draws the record at 1000 - Axis::base(record); a move from there must not jump.
#include "openosc/ui/scope/trace_move.hpp"
#include "openosc/ui/scope/viewport.hpp"
#include <initializer_list>
#include <unity.h>

using namespace openosc;
using namespace openosc::plot;

void setUp() {}
void tearDown() {}

namespace {
scope::ChannelMetadata channel(bool calibrated, int analog) {
    scope::ChannelMetadata m;
    m.enabled = true;
    m.calibrated = calibrated;
    m.analogPosition = analog;
    return m;
}
} // namespace

void test_calibrated_record_moves_with_its_zero() {
    // Zero at 120 (750 per mille) staged to 80 (500): the record is drawn 250 per mille lower.
    TEST_ASSERT_EQUAL_INT16(250, TraceMove::heldPosition(500, channel(true, 120), 80));
    TEST_ASSERT_EQUAL_INT16(500, TraceMove::heldPosition(500, channel(true, 120), 120));
}

void test_uncalibrated_record_stays_with_run() {
    // Raw codes carry their analog zero (Axis::base is 500 whatever it): the record is drawn as RUN.
    TEST_ASSERT_EQUAL_INT16(500, TraceMove::heldPosition(500, channel(false, 120), 80));
    TEST_ASSERT_EQUAL_INT16(531, TraceMove::heldPosition(531, channel(false, 120), 84));
}

void test_center_channels_and_a_move_agree() {
    // Center channels in HOLD: run 500 with the zero staged to 80, the record at 1000 - Axis::base.
    for (const bool calibrated : {true, false}) {
        const auto record = channel(calibrated, 120);
        TEST_ASSERT_EQUAL_INT16(1000 - Axis::base(record), TraceMove::heldPosition(500, record, 80));
    }
}

void test_limits() {
    TEST_ASSERT_EQUAL_INT16(-1000, TraceMove::heldPosition(-1000, channel(true, 160), 0));
    TEST_ASSERT_EQUAL_INT16(2000, TraceMove::heldPosition(2000, channel(true, 0), 160));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_calibrated_record_moves_with_its_zero);
    RUN_TEST(test_uncalibrated_record_stays_with_run);
    RUN_TEST(test_center_channels_and_a_move_agree);
    RUN_TEST(test_limits);
    return UNITY_END();
}
