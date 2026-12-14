// Retry::revert (bve#480): after a silence the module ended by itself (SpeedRevertMs, protocol.hpp), the link
// asks again from Baud. The request and its sequence stay; an ordinary one is sent whole at once at Baud, a
// long frame (sent only at an agreed speed) can only fetch its cached reply there. The deadline leaves at
// least RecoveryMs for that, and is never brought forward.
#include "openosc/companion/retry.hpp"
#include <unity.h>

using namespace openosc::companion;

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t Start = 1000, TimeoutMs = 2000;
// A request at agreed speed 3 that missed long enough to alternate it with Baud.
Retry doubted(Retry::Kind kind) {
    Retry retry;
    retry.start(kind, 3, Start, TimeoutMs);
    uint32_t now = Start;
    for (unsigned i = 0; i < Retry::FastMisses; ++i) retry.missed(now += Retry::FastGraceMs);
    TEST_ASSERT_EQUAL_UINT(3, retry.alternate());
    return retry;
}
} // namespace

void test_an_ordinary_request_goes_whole_at_baud() {
    Retry retry = doubted(Retry::Kind::Ordinary);
    const uint32_t now = Start + 1500;
    retry.revert(now);
    TEST_ASSERT_EQUAL_UINT(0, retry.speed());
    TEST_ASSERT_EQUAL_UINT(0, retry.alternate());
    TEST_ASSERT_EQUAL_UINT(0, retry.refusals());
    TEST_ASSERT_FALSE(retry.verifying());
    TEST_ASSERT_TRUE(retry.full());
    TEST_ASSERT_TRUE(retry.due(now));
    TEST_ASSERT_FALSE(retry.expired(now + Retry::RecoveryMs - 1));
}

void test_a_long_frame_only_fetches_at_baud() {
    Retry retry = doubted(Retry::Kind::Long);
    retry.revert(Start + 1500);
    TEST_ASSERT_EQUAL_UINT(0, retry.speed());
    TEST_ASSERT_FALSE(retry.full());
}

void test_a_later_deadline_is_kept() {
    Retry retry;
    retry.start(Retry::Kind::Ordinary, 2, Start, 10000);
    retry.revert(Start + 100); // RecoveryMs from here is before the request's own deadline.
    TEST_ASSERT_FALSE(retry.expired(Start + 9999));
    TEST_ASSERT_TRUE(retry.expired(Start + 10000));
}

void test_after_a_revert_the_misses_count_again() {
    Retry retry = doubted(Retry::Kind::Ordinary);
    uint32_t now = Start + 1500;
    retry.revert(now);
    retry.missed(now += 2); // One miss at Baud: no agreed speed is in doubt again.
    TEST_ASSERT_EQUAL_UINT(0, retry.speed());
    TEST_ASSERT_EQUAL_UINT(0, retry.alternate());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_an_ordinary_request_goes_whole_at_baud);
    RUN_TEST(test_a_long_frame_only_fetches_at_baud);
    RUN_TEST(test_a_later_deadline_is_kept);
    RUN_TEST(test_after_a_revert_the_misses_count_again);
    return UNITY_END();
}
