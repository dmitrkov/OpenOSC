// A decoder's levels on a channel with a current probe (GitHub #324): the thresholds and hysteresis
// are in thousandths of the channel's unit at the probe tip, so with a current probe they are
// milliamperes. Detail writes them in A, Save CSV names them _ma; a voltage probe keeps V and _mv.
#include "openosc/decode/table_text.hpp"
#include "openosc/decode/export/csv_stream.hpp"
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc;
using namespace openosc::decoding;

namespace {
std::string csv(scope::ProbeKind kind) {
    static ResultSet set;
    RecordKey key;
    key.valid = true;
    set.reset(key, 0, Protocol::Uart);
    set.samplesPerSecond = Rational{1000000, 1};
    set.status = DecodeStatus::Done;
    exporting::CsvContext context;
    auto &line = context.lines[context.lineCount++];
    line.role = "RX"; line.channel = 0; line.threshold = true;
    line.thresholdMv = 1650; line.hysteresisMv = 200;
    line.probe = kind;
    exporting::DecodeCsvStream stream;
    TEST_ASSERT_TRUE(stream.begin(set, context));
    std::string text;
    uint8_t chunk[64];
    for (size_t n; (n = stream.read(chunk, sizeof chunk)) != 0;) text.append(reinterpret_cast<const char *>(chunk), n);
    TEST_ASSERT_TRUE(stream.done());
    return text;
}
} // namespace

void setUp() {}
void tearDown() {}

void test_levels_in_the_channel_unit() {
    char text[24];
    TableText::millivolts(1650, text, sizeof text);
    TEST_ASSERT_EQUAL_STRING("1.650V", text); // As before.
    TableText::millivolts(1650, text, sizeof text, "A");
    TEST_ASSERT_EQUAL_STRING("1.650A", text);
    TableText::millivolts(-20, text, sizeof text, "A");
    TEST_ASSERT_EQUAL_STRING("-0.020A", text);
}

void test_csv_names_milliamperes() {
    const auto volts = csv(scope::ProbeKind::Voltage);
    TEST_ASSERT_NOT_NULL(std::strstr(volts.c_str(), "# line1_threshold_mv=1650"));
    TEST_ASSERT_NOT_NULL(std::strstr(volts.c_str(), "# line1_hysteresis_mv=200"));
    const auto amperes = csv(scope::ProbeKind::Current);
    TEST_ASSERT_NOT_NULL(std::strstr(amperes.c_str(), "# line1_threshold_ma=1650"));
    TEST_ASSERT_NOT_NULL(std::strstr(amperes.c_str(), "# line1_hysteresis_ma=200"));
    TEST_ASSERT_NULL(std::strstr(amperes.c_str(), "_mv="));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_levels_in_the_channel_unit);
    RUN_TEST(test_csv_names_milliamperes);
    return UNITY_END();
}
