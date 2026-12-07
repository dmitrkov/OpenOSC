// The software zero (src/calibration/zero_calibration.cpp) on trial frames of a grounded input, measured
// through the one ZeroSampler the calibration procedures share: only one of them runs at a time.
#include "openosc/calibration/zero_calibration.hpp"
#include "openosc/calibration/scope_calibration.hpp"
#include "openosc/acquisition/frame.hpp"
#include "openosc/acquisition/ranges.hpp"
#include <unity.h>

using namespace openosc;
using calibration::ZeroCalibration;
using calibration::ZeroProfile;
using calibration::ZeroSampler;

namespace {
constexpr unsigned Samples=4096, FramesPerPoint=ZeroCalibration::SamplesPerPoint/Samples;
constexpr uint16_t Crc=0x1234;
constexpr double Expected[2]={1,-1}; // The zero codes of the trial frames' metadata.
struct Store final : calibration::ZeroStore {
    bool available() const override { return true; }
    bool save(const ZeroProfile &values) override { saved=values; ++saves; return true; }
    ZeroProfile saved;
    unsigned saves=0;
};
uint16_t words[Samples];
uint32_t sequence=0;
// A two-channel trial frame taken at `at` ms: every point reads `first` on CH1 and `second` on CH2.
scope::FrameView frame(unsigned range,int first,int second,uint32_t at) {
    static const uint16_t *banks[]={words,nullptr,nullptr,nullptr};
    for (auto &word:words) word=uint16_t(uint8_t(int8_t(first))|uint16_t(uint8_t(int8_t(second)))<<8);
    scope::FrameMetadata metadata;
    metadata.samples=metadata.ring=Samples;
    metadata.samplesPerSecond={1000000,1};
    metadata.timebaseNs=ZeroSampler::TrialTimebaseNs;
    metadata.timestampUs=uint64_t(at)*1000;
    metadata.sequence=++sequence;
    metadata.layout=scope::Layout::Linear;
    for (unsigned c=0;c<2;++c) {
        auto &channel=metadata.channels[c];
        channel.enabled=channel.calibrated=true; channel.calibrationCrc=Crc; channel.zeroCode=Expected[c];
        channel.voltsPerCode=.01;
        channel.millivoltsPerDivision=scope::VoltageRanges::Values[range];
    }
    return scope::FrameView(metadata,banks,Samples);
}
// What a grounded input reads at a node: different at every range and node, a few codes off the zero.
int firstCode(unsigned range) { return 2+int(range%3); }
int secondCode(unsigned point) { return -3-int(point%4); }
// One node: the settle time, then frames until the procedure moves on.
bool measureNode(ZeroCalibration &zero,uint32_t &now,int first,int second) {
    const unsigned range=zero.range();
    now+=ZeroSampler::SettleMs;
    for (unsigned n=0;n<FramesPerPoint;++n)
        if (zero.observe(frame(range,first,second,now),now)) return n+1==FramesPerPoint;
    return false;
}

// The histograms are the bulk of a procedure; DataAccess keeps one sampler for all three of them.
void test_a_procedure_is_smaller_than_the_sampler() {
    TEST_ASSERT_LESS_THAN_UINT(sizeof(ZeroSampler),sizeof(ZeroCalibration));
}
void test_a_node_is_measured_through_the_shared_sampler() {
    CalibrationData factory;
    calibration::ScopeCalibration calibration(factory);
    Store store;
    ZeroSampler sampler;
    ZeroCalibration zero(store,calibration,sampler);
    uint32_t now=1000;
    zero.begin(ScopeRequest(),Crc,now);
    now+=ZeroSampler::SettleMs;
    TEST_ASSERT_FALSE(zero.observe(frame(0,3,-4,now),now));
    TEST_ASSERT_EQUAL_UINT32(Samples,sampler.samples());
    TEST_ASSERT_EQUAL_UINT32(Samples,zero.samples());
    for (unsigned n=1;n+1<FramesPerPoint;++n) TEST_ASSERT_FALSE(zero.observe(frame(0,3,-4,now),now));
    TEST_ASSERT_TRUE(zero.observe(frame(0,3,-4,now),now)); // The node is done: the next trial is due.
    TEST_ASSERT_EQUAL_UINT(1,zero.point());
    TEST_ASSERT_EQUAL_FLOAT(2,zero.result().codes[0][0][0]); // 3 - 1.
    TEST_ASSERT_EQUAL_FLOAT(-3,zero.result().codes[1][0][0]); // -4 - -1.
    TEST_ASSERT_EQUAL_UINT32(0,sampler.samples()); // The next node starts empty.
}
// A procedure begun after another left the sampler half full measures its own frames only.
void test_the_next_procedure_starts_an_empty_measurement() {
    CalibrationData factory;
    calibration::ScopeCalibration calibration(factory);
    Store store;
    ZeroSampler sampler;
    ZeroCalibration abandoned(store,calibration,sampler), zero(store,calibration,sampler);
    uint32_t now=1000;
    abandoned.begin(ScopeRequest(),Crc,now);
    now+=ZeroSampler::SettleMs;
    for (unsigned n=0;n<FramesPerPoint/2;++n) abandoned.observe(frame(0,9,9,now),now);
    TEST_ASSERT_EQUAL_UINT32(ZeroCalibration::SamplesPerPoint/2,sampler.samples());
    abandoned.cancel();
    zero.begin(ScopeRequest(),Crc,now);
    TEST_ASSERT_EQUAL_UINT32(0,sampler.samples());
    TEST_ASSERT_TRUE(measureNode(zero,now,3,-4));
    TEST_ASSERT_EQUAL_FLOAT(2,zero.result().codes[0][0][0]);
    TEST_ASSERT_EQUAL_FLOAT(-3,zero.result().codes[1][0][0]);
}
void test_a_complete_run_saves_every_node() {
    CalibrationData factory;
    calibration::ScopeCalibration calibration(factory);
    Store store;
    ZeroSampler sampler;
    ZeroCalibration zero(store,calibration,sampler);
    uint32_t now=5000;
    zero.begin(ScopeRequest(),Crc,now);
    for (unsigned node=0;node<ZeroProfile::Ranges*ZeroProfile::Points;++node) {
        TEST_ASSERT_TRUE(zero.active());
        TEST_ASSERT_TRUE(measureNode(zero,now,firstCode(zero.range()),secondCode(zero.point())));
    }
    TEST_ASSERT_TRUE(zero.state()==calibration::ZeroProcedure::State::Complete);
    TEST_ASSERT_EQUAL_UINT(100,zero.percent());
    TEST_ASSERT_TRUE(zero.commit());
    TEST_ASSERT_EQUAL_UINT(1,store.saves);
    TEST_ASSERT_TRUE(store.saved.enabled);
    TEST_ASSERT_EQUAL_HEX16(Crc,store.saved.factoryCrc);
    for (unsigned range=0;range<ZeroProfile::Ranges;++range)
        for (unsigned point=0;point<ZeroProfile::Points;++point) {
            TEST_ASSERT_EQUAL_FLOAT(float(firstCode(range)-Expected[0]),store.saved.codes[0][range][point]);
            TEST_ASSERT_EQUAL_FLOAT(float(secondCode(point)-Expected[1]),store.saved.codes[1][range][point]);
        }
}
// A grounded input reads within MaximumCorrection of the zero code; more is a signal, not an offset.
void test_an_input_off_the_zero_is_refused() {
    CalibrationData factory;
    calibration::ScopeCalibration calibration(factory);
    Store store;
    ZeroSampler sampler;
    ZeroCalibration zero(store,calibration,sampler);
    uint32_t now=1000;
    zero.begin(ScopeRequest(),Crc,now);
    now+=ZeroSampler::SettleMs;
    TEST_ASSERT_FALSE(zero.observe(frame(0,int(Expected[0]+ZeroProfile::MaximumCorrection)+1,-1,now),now));
    TEST_ASSERT_TRUE(zero.state()==calibration::ZeroProcedure::State::InvalidInput);
    TEST_ASSERT_EQUAL_UINT(0,store.saves);
}
}

void setUp() {}
void tearDown() {}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_procedure_is_smaller_than_the_sampler);
    RUN_TEST(test_a_node_is_measured_through_the_shared_sampler);
    RUN_TEST(test_the_next_procedure_starts_an_empty_measurement);
    RUN_TEST(test_a_complete_run_saves_every_node);
    RUN_TEST(test_an_input_off_the_zero_is_refused);
    return UNITY_END();
}
