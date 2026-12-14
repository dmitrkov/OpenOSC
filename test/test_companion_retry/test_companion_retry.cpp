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

void test_the_deadline_leaves_room_to_recover() {
    Retry retry;
    retry.start(Retry::Kind::Ordinary, 2, Start, TimeoutMs);
    retry.revert(Start + 1500); // TimeoutMs would end 500 ms later: RecoveryMs from the revert instead.
    TEST_ASSERT_FALSE(retry.expired(Start + 1500 + Retry::RecoveryMs - 1));
    TEST_ASSERT_TRUE(retry.expired(Start + 1500 + Retry::RecoveryMs));
}

// A long frame that met NotHeldLimit "not held" answers waits to verify at Baud; a revert ends that: the
// refusals, the verification and the pinned speed start again.
void test_a_verification_is_ended() {
    Retry retry;
    retry.start(Retry::Kind::Long, 3, Start, TimeoutMs);
    Retry::Refusal refusal = Retry::Refusal::Again;
    for (unsigned i = 0; i < Retry::NotHeldLimit; ++i) refusal = retry.notHeld(Start + i);
    TEST_ASSERT_EQUAL_INT(int(Retry::Refusal::Verify), int(refusal));
    TEST_ASSERT_TRUE(retry.verifying());
    retry.revert(Start + 100);
    TEST_ASSERT_FALSE(retry.verifying());
    TEST_ASSERT_EQUAL_UINT(0, retry.refusals());
    TEST_ASSERT_EQUAL_UINT(0, retry.alternate());
    TEST_ASSERT_TRUE(retry.due(Start + 100));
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
    retry.missed(now += 2); // The first miss after the revert: its fetch goes at once, at Baud.
    TEST_ASSERT_TRUE(retry.due(now));
    TEST_ASSERT_EQUAL_UINT(0, retry.speed());
    TEST_ASSERT_EQUAL_UINT(0, retry.alternate());
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_an_ordinary_request_goes_whole_at_baud);
    RUN_TEST(test_a_long_frame_only_fetches_at_baud);
    RUN_TEST(test_the_deadline_leaves_room_to_recover);
    RUN_TEST(test_a_verification_is_ended);
    RUN_TEST(test_a_later_deadline_is_kept);
    RUN_TEST(test_after_a_revert_the_misses_count_again);
    return UNITY_END();
}
