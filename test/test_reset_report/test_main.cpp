// How the previous run ended, as the instrument reports it (fork #41): SYSTem:RESet?, the About page's line and
// the notice at the start. The reset flags are RCC_RSR bits (vendor/cmsis/stm32h7b0xx.h, RCC_RSR_*_Pos: BORRSTF 21,
// PINRSTF 22, PORRSTF 23, SFTRSTF 24, IWDG1RSTF 26, WWDG1RSTF 28); the causes are ResetRecord::Cause.
#include "openosc/platform/reset_report.hpp"
#include "openosc/platform/watchdog.hpp"
#include <cstring>
#include <initializer_list>
#include <unity.h>

using openosc::Diagnostics;
using openosc::ResetRecord;
using openosc::ResetReport;
using openosc::RunStage;

namespace {
constexpr uint32_t Brownout = 1u << 21, Pin = 1u << 22, PowerOn = 1u << 23, Software = 1u << 24, Watchdog = 1u << 26,
                   Window = 1u << 28;

// A start with these reset flags after a run that left this record (None: no valid record).
ResetReport run(uint32_t flags, ResetRecord::Cause cause = ResetRecord::Cause::None, uint32_t pc = 0, uint32_t detail = 0,
                RunStage::Stage stage = RunStage::None) {
    Diagnostics d = {};
    d.lastStage = stage;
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
// A sealed record of this image and cause, as a run leaves it.
ResetRecord left(ResetRecord::Source source, ResetRecord::Cause cause) {
    ResetRecord r = {};
    r.cause = uint32_t(cause); r.source = uint32_t(source); r.pc = 0x08051234;
    ResetRecord::seal(r);
    return r;
}
// A malloc in an image, which has no C heap, ends its run with this record (Watchdog::HeapFailure: "HEAP").
ResetRecord heapEnd(ResetRecord::Source source) {
    ResetRecord r = left(source, ResetRecord::Cause::InitFailure);
    r.detail = openosc::Watchdog::HeapFailure;
    ResetRecord::seal(r);
    return r;
}
} // namespace

void setUp() {}
void tearDown() {}

void test_the_query_lists_the_flags_and_the_whole_record() {
    Diagnostics d = {};
    d.resetFlags = Software | Pin; d.lastCause = uint32_t(ResetRecord::Cause::Fault);
    d.lastSource = uint32_t(ResetRecord::Source::Application); d.lastPc = 0x0804a1b2; d.lastLr = 0x08051235;
    d.lastCfsr = 0x00008200; d.lastHfsr = 0x40000000; d.lastDetail = 0x20013b70; d.watchdog = 1;
    d.lastStage = RunStage::Display;
    const char *expected = "0x01400000,1,2,0x0804A1B2,0x08051235,0x00008200,0x40000000,0x20013B70,1,6";
    char text[ResetReport::TextBytes];
    TEST_ASSERT_EQUAL_UINT(std::strlen(expected), ResetReport::of(d).text(text, sizeof text));
    TEST_ASSERT_EQUAL_STRING(expected, text);
}
void test_a_run_without_a_record_answers_cause_zero() {
    char text[ResetReport::TextBytes];
    run(Watchdog | Pin).text(text, sizeof text);
    TEST_ASSERT_EQUAL_STRING("0x04400000,0,0,0x00000000,0x00000000,0x00000000,0x00000000,0x00000000,0,0", text);
}
void test_the_longest_answer_fits_and_a_short_buffer_gets_nothing() {
    const ResetReport all = {0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff, 0xffffffff,
                             0xffffffff};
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
// A failed LVGL assertion (fork #42) is recorded and resets at once, where it spun until the watchdog's reset.
void test_an_assertion_is_a_record_of_its_own() {
    ResetRecord r = left(ResetRecord::Source::Application, ResetRecord::Cause::Assert);
    TEST_ASSERT_TRUE(ResetRecord::valid(r));
    r.cause = uint32_t(ResetRecord::Cause::Assert) + 1; ResetRecord::seal(r);
    TEST_ASSERT_FALSE(ResetRecord::valid(r)); // No cause is known past it.
    const auto report = run(Software | Pin, ResetRecord::Cause::Assert, 0x0804a1b2, 0x00400020);
    TEST_ASSERT_TRUE(report.unexpected());
    TEST_ASSERT_EQUAL_STRING("SOFT assert 0804A1B2", brief(report));
}
// A fault while the failed assertion's heap is read does not replace the assertion's record: only this image's
// sealed Assert record counts.
void test_a_fault_after_an_assertion_keeps_the_assertion() {
    const auto app = ResetRecord::Source::Application, recovery = ResetRecord::Source::Recovery;
    ResetRecord r = left(app, ResetRecord::Cause::Assert);
    TEST_ASSERT_TRUE(ResetRecord::asserted(r, app));
    TEST_ASSERT_FALSE(ResetRecord::asserted(r, recovery));
    const ResetRecord stall = left(app, ResetRecord::Cause::Stall);
    TEST_ASSERT_FALSE(ResetRecord::asserted(stall, app));
    r.pc ^= 1; // Unsealed: a record being written, or no record.
    TEST_ASSERT_FALSE(ResetRecord::asserted(r, app));
    r = {};
    TEST_ASSERT_FALSE(ResetRecord::asserted(r, app));
}
// The main loop's stage word (RunStage) is RAM a power-on leaves random: only a marked, known stage counts.
void test_the_stage_word_holds_only_a_marked_stage() {
    TEST_ASSERT_EQUAL_UINT32(RunStage::Display, RunStage::stage(RunStage::word(RunStage::Display)));
    TEST_ASSERT_EQUAL_UINT32(RunStage::Start, RunStage::stage(RunStage::word(RunStage::Start)));
    TEST_ASSERT_EQUAL_UINT32(RunStage::None, RunStage::stage(0));
    TEST_ASSERT_EQUAL_UINT32(RunStage::None, RunStage::stage(0xffffffff));
    TEST_ASSERT_EQUAL_UINT32(RunStage::None, RunStage::stage(RunStage::Display)); // Unmarked.
    TEST_ASSERT_EQUAL_UINT32(RunStage::None, RunStage::stage(RunStage::Mark | RunStage::Count));
}
// A watchdog reset that left no record (a loop that never serviced, interrupts masked, a core lockup) still
// tells where the main loop was. A record says more than the stage, and a requested restart needs neither.
void test_a_watchdog_reset_without_a_record_names_the_stage() {
    TEST_ASSERT_EQUAL_STRING("IWDG at display", brief(run(Watchdog | Pin, ResetRecord::Cause::None, 0, 0, RunStage::Display)));
    TEST_ASSERT_EQUAL_STRING("IWDG at start", brief(run(Watchdog | Pin, ResetRecord::Cause::None, 0, 0, RunStage::Start)));
    TEST_ASSERT_EQUAL_STRING("IWDG stall 08051234",
                             brief(run(Watchdog | Pin, ResetRecord::Cause::Stall, 0x08051234, 3100, RunStage::Render)));
    TEST_ASSERT_EQUAL_STRING("SOFT", brief(run(Software | Pin, ResetRecord::Cause::None, 0, 0, RunStage::Input)));
    for (unsigned stage = RunStage::Start; stage < RunStage::Count; ++stage) {
        char text[ResetReport::BriefBytes];
        const size_t length = run(Window | Watchdog | Pin, ResetRecord::Cause::None, 0, 0, RunStage::Stage(stage)).brief(text, sizeof text);
        TEST_ASSERT_GREATER_THAN_UINT(8, length); // "WWDG at " and a name.
        TEST_ASSERT_LESS_THAN_UINT(ResetReport::BriefBytes - 1, length); // Not cut.
    }
}
void test_a_record_whose_flags_were_lost_still_names_its_cause() {
    TEST_ASSERT_EQUAL_STRING("stack 0", brief(run(0, ResetRecord::Cause::StackOverflow)));
}
void test_the_brief_text_is_cut_to_its_buffer() {
    char text[8];
    run(Software | Pin, ResetRecord::Cause::Fault, 0x0804a1b2).brief(text, sizeof text);
    TEST_ASSERT_EQUAL_STRING("SOFT fa", text);
}
// A requested end (a power off, a restart, a start of the other image) in the pass that recorded a stall: the
// stall is taken back, as the main loop's next pass would have.
void test_a_requested_end_forgets_a_stall_of_its_own_image() {
    ResetRecord r = left(ResetRecord::Source::Application, ResetRecord::Cause::Stall);
    ResetRecord::forgetStall(r, ResetRecord::Source::Application);
    TEST_ASSERT_FALSE(ResetRecord::valid(r));
    r = left(ResetRecord::Source::Recovery, ResetRecord::Cause::Stall);
    ResetRecord::forgetStall(r, ResetRecord::Source::Recovery);
    TEST_ASSERT_FALSE(ResetRecord::valid(r));
}
void test_a_requested_end_keeps_the_other_images_record_and_a_failure() {
    // The application's failure Recovery carries to the application's next start.
    ResetRecord r = left(ResetRecord::Source::Application, ResetRecord::Cause::Stall);
    ResetRecord::forgetStall(r, ResetRecord::Source::Recovery);
    TEST_ASSERT_TRUE(ResetRecord::valid(r));
    for (const auto cause : {ResetRecord::Cause::Fault, ResetRecord::Cause::Interrupt, ResetRecord::Cause::InitFailure,
                             ResetRecord::Cause::StackOverflow}) {
        r = left(ResetRecord::Source::Application, cause);
        ResetRecord::forgetStall(r, ResetRecord::Source::Application);
        TEST_ASSERT_TRUE(ResetRecord::valid(r));
    }
}
// Recovery reads the application's failure and leaves it for the application's next start: a wait of its own
// that stalls must not replace it.
void test_only_another_images_valid_record_is_kept_from_a_stall() {
    const ResetRecord fault = left(ResetRecord::Source::Application, ResetRecord::Cause::Fault);
    TEST_ASSERT_TRUE(ResetRecord::another(fault, ResetRecord::Source::Recovery));
    TEST_ASSERT_FALSE(ResetRecord::another(fault, ResetRecord::Source::Application));
    const ResetRecord none = {};
    TEST_ASSERT_FALSE(ResetRecord::another(none, ResetRecord::Source::Recovery));
}
// A stall is the weakest record: it may still be taken back, so it replaces nothing that is to be reported.
// Recovery keeps the application's failure and, of its own, a failed start and a malloc (fork #61) for the
// application's next start; a slow step in its menu must not replace any of them. A stall of its own is
// replaced by the newer one.
void test_a_stall_replaces_only_a_stall_of_its_own_image() {
    const auto recovery = ResetRecord::Source::Recovery, application = ResetRecord::Source::Application;
    const ResetRecord malloc = heapEnd(recovery), start = left(recovery, ResetRecord::Cause::InitFailure),
                      fault = left(application, ResetRecord::Cause::Fault), others = left(application, ResetRecord::Cause::Stall),
                      own = left(recovery, ResetRecord::Cause::Stall), none = {};
    TEST_ASSERT_TRUE(ResetRecord::outlastsStall(malloc, recovery));
    TEST_ASSERT_TRUE(ResetRecord::outlastsStall(start, recovery));
    TEST_ASSERT_TRUE(ResetRecord::outlastsStall(fault, recovery));
    TEST_ASSERT_TRUE(ResetRecord::outlastsStall(others, recovery));
    TEST_ASSERT_FALSE(ResetRecord::outlastsStall(own, recovery));
    TEST_ASSERT_FALSE(ResetRecord::outlastsStall(none, recovery));
}
// Recovery started the application in the pass that recorded a stall (a slow NOR step before its START): no
// reset followed, and a Recovery in flash from before the stall was taken back there still leaves the record.
void test_a_recovery_stall_without_a_watchdog_reset_is_expected() {
    Diagnostics d = {};
    d.resetFlags = Software | Pin; d.lastCause = uint32_t(ResetRecord::Cause::Stall);
    d.lastSource = uint32_t(ResetRecord::Source::Recovery); d.lastPc = 0x08012345;
    TEST_ASSERT_FALSE(ResetReport::of(d).unexpected());
    d.resetFlags = Watchdog | Pin; // Recovery did stall and the watchdog reset it.
    TEST_ASSERT_TRUE(ResetReport::of(d).unexpected());
    d.resetFlags = Software | Pin; d.lastSource = uint32_t(ResetRecord::Source::Application);
    TEST_ASSERT_TRUE(ResetReport::of(d).unexpected());
}
// Recovery's start after Recovery itself failed: its menu, once, instead of an auto-start into the same failure.
void test_recovery_takes_its_own_fault_once() {
    for (const auto cause : {ResetRecord::Cause::Fault, ResetRecord::Cause::Interrupt}) {
        ResetRecord r = left(ResetRecord::Source::Recovery, cause);
        TEST_ASSERT_TRUE(ResetRecord::takeRecoveryFault(r, openosc::Watchdog::HeapFailure));
        TEST_ASSERT_FALSE(ResetRecord::valid(r));
        TEST_ASSERT_FALSE(ResetRecord::takeRecoveryFault(r, openosc::Watchdog::HeapFailure));
    }
}
// A malloc on Recovery's way to the application would end every start the same way (fork #61): the menu
// comes up for it too. Its record stays: Recovery shows no cause, so the application reports it at its next
// start and consumes it, and until then every start brings the menu.
void test_recovery_shows_its_menu_after_its_own_malloc_and_keeps_the_record() {
    ResetRecord r = heapEnd(ResetRecord::Source::Recovery);
    TEST_ASSERT_TRUE(ResetRecord::takeRecoveryFault(r, openosc::Watchdog::HeapFailure));
    TEST_ASSERT_TRUE(ResetRecord::valid(r));
    TEST_ASSERT_EQUAL_HEX32(openosc::Watchdog::HeapFailure, r.detail);
    TEST_ASSERT_TRUE(ResetRecord::takeRecoveryFault(r, openosc::Watchdog::HeapFailure));
    // The application's start after the menu's START: the notice names the malloc.
    Diagnostics d = {};
    d.resetFlags = Watchdog | Pin; d.lastCause = r.cause; d.lastSource = r.source; d.lastDetail = r.detail;
    TEST_ASSERT_TRUE(ResetReport::of(d).unexpected());
    TEST_ASSERT_EQUAL_STRING("IWDG init 48454150", brief(ResetReport::of(d)));
}
void test_recovery_leaves_its_other_records_and_the_applications() {
    // A start that failed for another reason (2: Recovery's display) and a stall go on as before.
    ResetRecord r = left(ResetRecord::Source::Recovery, ResetRecord::Cause::InitFailure);
    r.detail = 2;
    ResetRecord::seal(r);
    TEST_ASSERT_FALSE(ResetRecord::takeRecoveryFault(r, openosc::Watchdog::HeapFailure));
    TEST_ASSERT_TRUE(ResetRecord::valid(r));
    r = left(ResetRecord::Source::Recovery, ResetRecord::Cause::Stall);
    TEST_ASSERT_FALSE(ResetRecord::takeRecoveryFault(r, openosc::Watchdog::HeapFailure));
    TEST_ASSERT_TRUE(ResetRecord::valid(r));
    // The application's failures are the application's to report.
    r = heapEnd(ResetRecord::Source::Application);
    TEST_ASSERT_FALSE(ResetRecord::takeRecoveryFault(r, openosc::Watchdog::HeapFailure));
    TEST_ASSERT_TRUE(ResetRecord::valid(r));
    r = left(ResetRecord::Source::Application, ResetRecord::Cause::Fault);
    TEST_ASSERT_FALSE(ResetRecord::takeRecoveryFault(r, openosc::Watchdog::HeapFailure));
    TEST_ASSERT_TRUE(ResetRecord::valid(r));
}
void test_no_record_stays_no_record() {
    ResetRecord r = {};
    ResetRecord::forgetStall(r, ResetRecord::Source::Application);
    TEST_ASSERT_FALSE(ResetRecord::valid(r));
    TEST_ASSERT_EQUAL_UINT32(0, r.magic);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_requested_end_forgets_a_stall_of_its_own_image);
    RUN_TEST(test_a_requested_end_keeps_the_other_images_record_and_a_failure);
    RUN_TEST(test_only_another_images_valid_record_is_kept_from_a_stall);
    RUN_TEST(test_a_stall_replaces_only_a_stall_of_its_own_image);
    RUN_TEST(test_a_recovery_stall_without_a_watchdog_reset_is_expected);
    RUN_TEST(test_no_record_stays_no_record);
    RUN_TEST(test_recovery_takes_its_own_fault_once);
    RUN_TEST(test_recovery_shows_its_menu_after_its_own_malloc_and_keeps_the_record);
    RUN_TEST(test_recovery_leaves_its_other_records_and_the_applications);
    RUN_TEST(test_the_query_lists_the_flags_and_the_whole_record);
    RUN_TEST(test_a_run_without_a_record_answers_cause_zero);
    RUN_TEST(test_the_longest_answer_fits_and_a_short_buffer_gets_nothing);
    RUN_TEST(test_a_record_or_a_watchdog_flag_is_an_unexpected_reset);
    RUN_TEST(test_power_on_and_a_requested_restart_are_expected);
    RUN_TEST(test_the_brief_text_names_the_reset_and_the_cause);
    RUN_TEST(test_the_brief_text_without_a_record_is_the_reset_alone);
    RUN_TEST(test_a_record_whose_flags_were_lost_still_names_its_cause);
    RUN_TEST(test_the_brief_text_is_cut_to_its_buffer);
    RUN_TEST(test_an_assertion_is_a_record_of_its_own);
    RUN_TEST(test_a_fault_after_an_assertion_keeps_the_assertion);
    RUN_TEST(test_the_stage_word_holds_only_a_marked_stage);
    RUN_TEST(test_a_watchdog_reset_without_a_record_names_the_stage);
    return UNITY_END();
}
