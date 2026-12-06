// Recovery's FORMAT on the protected volume (fork #34): the marker that says a format is under way
// ("FORMAT INTERRUPTED. FORMAT DISK AGAIN" at the next start) is written right before the first block of
// the new volume reaches the NOR, not when FORMAT starts. A power cut before that keeps the old volume
// with its journal; one after it is reported; the old journal's marker is gone before any block of the
// new volume is written, so a start never takes a half-made volume over. Power cuts stop an erase or a
// program outright or, torn, half done (test/support/ram_nor.hpp).
#include "nor_stack.hpp"
#include "openosc/storage/fat/formatter.hpp"
#include <cstdio>
#include <unity.h>

using openosc::fat::Formatter;

namespace {
constexpr const char* Kept = "/openosc/KEEP.TXT";
constexpr char Text[] = "the old volume's file";
std::vector<uint8_t> old;

// FORMAT on the old volume, the power cut after `cut` NOR operations (-1: none); `begun`: the cut only
// after begin() (the confirmation). The NOR operations it took.
unsigned formatCut(int cut, bool torn, bool begun = false) {
    test::nor.bytes = old;
    test::nor.restore();
    test::nor.torn = torn;
    const unsigned before = test::nor.operations;
    {
        auto stack = test::mounted();
        Formatter formatter(stack->disk, stack->fs);
        if (!begun) test::nor.operationsLeft = cut;
        if (formatter.begin()) {
            if (begun) test::nor.operationsLeft = cut;
            while (formatter.busy()) formatter.service();
        }
    }
    const unsigned operations = test::nor.operations - before;
    test::nor.restore();
    return operations;
}
// Old: the old volume and its journal. Unprotected: the old volume, its journal off (a cut inside the
// marker's own erase and program: no marker of either kind). Interrupted: reported. New: the new volume.
enum class Outcome { Old, Unprotected, Interrupted, New, Count };
// The next start after formatCut. On the heap: a failed assertion leaves FatFs no pointer into a frame.
Outcome restart(const char* where) {
    const unsigned erases = test::nor.erases;
    auto& stack = *new test::Stack;
    const std::unique_ptr<test::Stack> owner(&stack);
    TEST_ASSERT_TRUE_MESSAGE(stack.norReady, where);
    if (!stack.diskReady) {
        TEST_ASSERT_EQUAL_STRING_MESSAGE("FORMAT INTERRUPTED. FORMAT DISK AGAIN", stack.disk.error(), where);
        return Outcome::Interrupted;
    }
    TEST_ASSERT_EQUAL_MESSAGE(erases, test::nor.erases, where); // No takeover, no replay.
    TEST_ASSERT_TRUE_MESSAGE(stack.fs.mount(), where);
    std::vector<uint8_t> bytes;
    const bool kept = test::readFile(Kept, bytes);
    if (kept) {
        TEST_ASSERT_EQUAL_MESSAGE(sizeof Text, bytes.size(), where);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(Text, bytes.data(), sizeof Text, where);
    }
    if (!stack.disk.journaled()) {
        TEST_ASSERT_TRUE_MESSAGE(kept, where); // Only the old volume may be left without its journal.
        return Outcome::Unprotected;
    }
    return kept ? Outcome::Old : Outcome::New;
}
} // namespace

void setUp() {
    if (!old.empty()) return;
    test::format();
    {
        auto stack = test::mounted();
        TEST_ASSERT_TRUE(test::writeFile(Kept, Text, sizeof Text));
    }
    // The new volume's boot sector would equal the old one (the host's FatFs dates every volume alike):
    // another serial number (BS_VolID, bytes 39-42), taken over once here, so a start that took a
    // half-made volume over would show (its erases).
    test::nor.bytes[39] ^= 0x5a;
    {
        test::Stack stack;
        TEST_ASSERT_TRUE(stack.diskReady && stack.disk.journaled());
    }
    old = test::nor.bytes;
}
void tearDown() {}

// Confirmed, then the power went before FORMAT wrote anything: the old volume, its journal on.
void test_a_cut_right_after_the_confirmation_keeps_the_old_volume() {
    formatCut(0, false, true);
    TEST_ASSERT_EQUAL(int(Outcome::Old), int(restart("cut at the confirmation")));
}

void test_a_whole_format_makes_the_new_volume() {
    formatCut(-1, false);
    TEST_ASSERT_EQUAL(int(Outcome::New), int(restart("no cut")));
}

void test_a_cut_anywhere_keeps_the_old_volume_or_is_reported() {
    const unsigned operations = formatCut(-1, false);
    TEST_ASSERT_GREATER_THAN_UINT(10, operations);
    unsigned outcomes[unsigned(Outcome::Count)] = {};
    for (const bool torn : {false, true}) {
        for (unsigned cut = 0; cut < operations; ++cut) {
            formatCut(int(cut), torn);
            char where[48];
            std::snprintf(where, sizeof where, "cut %u of %u, torn %d", cut, operations, int(torn));
            ++outcomes[unsigned(restart(where))];
        }
    }
    std::printf("old %u, unprotected %u, interrupted %u, new %u of %u cuts\n", outcomes[0], outcomes[1],
                outcomes[2], outcomes[3], 2 * operations);
    TEST_ASSERT_GREATER_THAN_UINT(0, outcomes[unsigned(Outcome::Old)]);
    TEST_ASSERT_GREATER_THAN_UINT(0, outcomes[unsigned(Outcome::Interrupted)]);
    // Without the journal only by a cut in the marker's erase or program, whole or torn: 4 cuts at most.
    TEST_ASSERT_LESS_OR_EQUAL_UINT(4, outcomes[unsigned(Outcome::Unprotected)]);
}

// The way out of "FORMAT INTERRUPTED": FORMAT again, on the disk the start refused.
void test_an_interrupted_format_is_formatted_again() {
    for (unsigned cut = 0;; ++cut) { // The first cut that the next start reports.
        TEST_ASSERT_LESS_THAN_UINT(100, cut);
        formatCut(int(cut), false);
        test::Stack stack;
        if (!stack.diskReady) break;
    }
    bool complete = false;
    {
        test::Stack stack;
        TEST_ASSERT_FALSE(stack.diskReady); // "FORMAT INTERRUPTED".
        Formatter formatter(stack.disk, stack.fs);
        if (formatter.begin()) while (formatter.busy()) formatter.service();
        complete = formatter.state() == Formatter::State::Complete;
    }
    TEST_ASSERT_TRUE(complete);
    TEST_ASSERT_EQUAL(int(Outcome::New), int(restart("formatted again")));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_an_interrupted_format_is_formatted_again);
    RUN_TEST(test_a_cut_right_after_the_confirmation_keeps_the_old_volume);
    RUN_TEST(test_a_whole_format_makes_the_new_volume);
    RUN_TEST(test_a_cut_anywhere_keeps_the_old_volume_or_is_reported);
    return UNITY_END();
}
