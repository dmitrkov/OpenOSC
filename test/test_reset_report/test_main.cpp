// How the previous run ended, as the instrument reports it (fork #41): SYSTem:RESet?, the About page's line and
// the notice at the start. The reset flags are RCC_RSR bits (vendor/cmsis/stm32h7b0xx.h, RCC_RSR_*_Pos: BORRSTF 21,
// PINRSTF 22, PORRSTF 23, SFTRSTF 24, IWDG1RSTF 26, WWDG1RSTF 28); the causes are ResetRecord::Cause.
#include "openosc/platform/reset_report.hpp"
#include <cstring>
#include <unity.h>

using openosc::Diagnostics;
using openosc::ResetRecord;
using openosc::ResetReport;

namespace {
constexpr uint32_t Brownout = 1u << 21, Pin = 1u << 22, PowerOn = 1u << 23, Software = 1u << 24, Watchdog = 1u << 26,
                   Window = 1u << 28;

// A start with these reset flags after a run that left this record (None: no valid record).
ResetReport run(uint32_t flags, ResetRecord::Cause cause = ResetRecord::Cause::None, uint32_t pc = 0, uint32_t detail = 0) {
    Diagnostics d = {};
    d.resetFlags = flags;
    d.lastCause = uint32_t(cause);
    d.lastSource = cause == ResetRecord::Cause::None ? 0 : uint32_t(ResetRecord::Source::Application);
    d.lastPc = pc;
    d.lastDetail = detail;
    return ResetReport::of(d);
}
const char *brief(const ResetReport &report) {
    static char text[ResetReport::BriefBytes];
    report.brief(text, sizeof text);
    return text;
}
} // namespace

void setUp() {}
void tearDown() {}

void test_the_query_lists_the_flags_and_the_whole_record() {
    Diagnostics d = {};
    d.resetFlags = Software | Pin; d.lastCause = uint32_t(ResetRecord::Cause::Fault);
    d.lastSource = uint32_t(ResetRecord::Source::Application); d.lastPc = 0x0804a1b2; d.lastLr = 0x08051235;
    d.lastCfsr = 0x00008200; d.lastHfsr = 0x40000000; d.lastDetail = 0x20013b70; d.watchdog = 1;
    const char *expected = "0x01400000,1,2,0x0804A1B2,0x08051235,0x00008200,0x40000000,0x20013B70,1";
    char text[ResetReport::TextBytes];
    TEST_ASSERT_EQUAL_UINT(std::strlen(expected), ResetReport::of(d).text(text, sizeof text));
    TEST_ASSERT_EQUAL_STRING(expected, text);
}
void test_a_run_without_a_record_answers_cause_zero() {
    char text[ResetReport::TextBytes];
    run(Watchdog | Pin).text(text, sizeof text);
    TEST_ASSERT_EQUAL_STRING("0x04400000,0,0,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0", text);
}
void test_the_longest_answer_fits_and_a_short_buffer_gets_nothing() {
    const ResetReport all = {0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff};
    char text[ResetReport::TextBytes];
    const size_t length = all.text(text, sizeof text);
    TEST_ASSERT_EQUAL_UINT(std::strlen(text), length);
    TEST_ASSERT_GREATER_THAN_UINT(0, length);
    char small[16] = "stale";
    TEST_ASSERT_EQUAL_UINT(0, all.text(small, sizeof small));
    TEST_ASSERT_EQUAL_STRING("", small);
}
void test_a_record_or_a_watchdog_flag_is_an_unexpected_reset() {
    TEST_ASSERT_TRUE(run(Watchdog | Pin, ResetRecord::Cause::StackOverflow).unexpected());
    TEST_ASSERT_TRUE(run(Software | Pin, ResetRecord::Cause::Fault, 0x08040400).unexpected());
    TEST_ASSERT_TRUE(run(Watchdog | Pin).unexpected()); // A hang that recorded nothing.
    TEST_ASSERT_TRUE(run(Window | Pin).unexpected());
    TEST_ASSERT_TRUE(run(0, ResetRecord::Cause::Stall).unexpected()); // The flags did not survive the loader.
}
void test_power_on_and_a_requested_restart_are_expected() {
    TEST_ASSERT_FALSE(run(PowerOn | Brownout | Pin).unexpected());
    TEST_ASSERT_FALSE(run(Software | Pin).unexpected()); // Restart, an update, the soft off.
    TEST_ASSERT_FALSE(run(Pin).unexpected());
    TEST_ASSERT_FALSE(run(0).unexpected());
}
void test_the_brief_text_names_the_reset_and_the_cause() {
    TEST_ASSERT_EQUAL_STRING("IWDG stack 12", brief(run(Watchdog | Pin, ResetRecord::Cause::StackOverflow, 0, 12)));
    TEST_ASSERT_EQUAL_STRING("SOFT fault 0804A1B2", brief(run(Software | Pin, ResetRecord::Cause::Fault, 0x0804a1b2)));
    TEST_ASSERT_EQUAL_STRING("SOFT irq 93", brief(run(Software | Pin, ResetRecord::Cause::Interrupt, 0, 93)));
    TEST_ASSERT_EQUAL_STRING("IWDG stall 08051234", brief(run(Watchdog | Pin, ResetRecord::Cause::Stall, 0x08051234, 3100)));
    TEST_ASSERT_EQUAL_STRING("IWDG init 57440001", brief(run(Watchdog | Pin, ResetRecord::Cause::InitFailure, 0, 0x57440001)));
}
void test_the_brief_text_without_a_record_is_the_reset_alone() {
    TEST_ASSERT_EQUAL_STRING("IWDG", brief(run(Watchdog | Pin)));
    TEST_ASSERT_EQUAL_STRING("WWDG", brief(run(Window | Watchdog | Pin)));
    TEST_ASSERT_EQUAL_STRING("SOFT", brief(run(Software | Pin)));
    TEST_ASSERT_EQUAL_STRING("POWER", brief(run(PowerOn | Brownout | Pin)));
    TEST_ASSERT_EQUAL_STRING("POWER", brief(run(Brownout | Pin)));
    TEST_ASSERT_EQUAL_STRING("PIN", brief(run(Pin)));
    TEST_ASSERT_EQUAL_STRING("none", brief(run(0)));
}
void test_a_record_whose_flags_were_lost_still_names_its_cause() {
    TEST_ASSERT_EQUAL_STRING("stack 0", brief(run(0, ResetRecord::Cause::StackOverflow)));
}
void test_the_brief_text_is_cut_to_its_buffer() {
    char text[8];
    run(Software | Pin, ResetRecord::Cause::Fault, 0x0804a1b2).brief(text, sizeof text);
    TEST_ASSERT_EQUAL_STRING("SOFT fa", text);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_query_lists_the_flags_and_the_whole_record);
    RUN_TEST(test_a_run_without_a_record_answers_cause_zero);
    RUN_TEST(test_the_longest_answer_fits_and_a_short_buffer_gets_nothing);
    RUN_TEST(test_a_record_or_a_watchdog_flag_is_an_unexpected_reset);
    RUN_TEST(test_power_on_and_a_requested_restart_are_expected);
    RUN_TEST(test_the_brief_text_names_the_reset_and_the_cause);
    RUN_TEST(test_the_brief_text_without_a_record_is_the_reset_alone);
    RUN_TEST(test_a_record_whose_flags_were_lost_still_names_its_cause);
    RUN_TEST(test_the_brief_text_is_cut_to_its_buffer);
    return UNITY_END();
}
