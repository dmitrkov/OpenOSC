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
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_painted_stack_reports_how_much_was_never_reached);
    RUN_TEST(test_an_empty_range_paints_nothing);
    return UNITY_END();
}
