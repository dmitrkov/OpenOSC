// How deep the stack has gone (fork, StackDepth): the free stack is painted at start; the words still
// holding the pattern, from the lowest up, were never reached since. A Scope screenshot, AUTO or a mode
// change that came within 0.4 KiB of the guard reset dk.5 (fork #12): the instrument now reports its margin.
#include "openosc/platform/stack_depth.hpp"
#include <unity.h>

using openosc::StackDepth;

namespace {
constexpr size_t Painted = 100;
volatile uint32_t words[Painted];
} // namespace

void setUp() {}
void tearDown() {}

void test_a_painted_stack_reports_how_much_was_never_reached() {
    StackDepth::paint(words, words + Painted);
    TEST_ASSERT_EQUAL(Painted, StackDepth::painted());
    TEST_ASSERT_EQUAL(Painted, StackDepth::untouched());
    words[30] = 0x1234; // The stack came down to here (it grows towards the lowest word).
    TEST_ASSERT_EQUAL(30, StackDepth::untouched());
    words[10] = StackDepth::Pattern + 1;
    TEST_ASSERT_EQUAL(10, StackDepth::untouched());
    words[0] = 0;
    TEST_ASSERT_EQUAL(0, StackDepth::untouched()); // At the guard.
}
void test_an_empty_range_paints_nothing() {
    StackDepth::paint(words + 10, words + 10);
    TEST_ASSERT_EQUAL(0, StackDepth::painted());
    TEST_ASSERT_EQUAL(0, StackDepth::untouched());
    StackDepth::paint(words + 20, words + 10); // A frame below the guard: nothing to count.
    TEST_ASSERT_EQUAL(0, StackDepth::painted());
    TEST_ASSERT_EQUAL(0, StackDepth::untouched());
}
// Only [from, to): the guard below and the caller's frame above keep their words.
void test_paint_stays_inside_its_range() {
    for (auto &word : words) word = 0x11111111u;
    StackDepth::paint(words + 10, words + 40);
    TEST_ASSERT_EQUAL(30, StackDepth::painted());
    TEST_ASSERT_EQUAL_HEX32(0x11111111u, words[9]);
    TEST_ASSERT_EQUAL_HEX32(StackDepth::Pattern, words[10]);
    TEST_ASSERT_EQUAL_HEX32(StackDepth::Pattern, words[39]);
    TEST_ASSERT_EQUAL_HEX32(0x11111111u, words[40]);
}
// What the caller keeps below its frame (fork): the stack pointer, less a margin, as the top.
void test_the_top_below_a_stack_pointer() {
    TEST_ASSERT_TRUE(words + 36 == StackDepth::topBelow(words + 100, 256));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_painted_stack_reports_how_much_was_never_reached);
    RUN_TEST(test_an_empty_range_paints_nothing);
    RUN_TEST(test_paint_stays_inside_its_range);
    RUN_TEST(test_the_top_below_a_stack_pointer);
    return UNITY_END();
}
