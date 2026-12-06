// The 360 MHz guard's states (fork #26): one length, so each rewrites the file in place; a padded state,
// and an older build's unpadded one, read as that state; anything else (a torn write, other bytes after
// the JSON) does not. BootGuard::read turns a non-match into Pending (200 MHz).
#include "openosc/application/boot_guard_state.hpp"
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc::boot_guard;

namespace {
bool reads(const std::string &file, const char *state) { return equal(file.data(), file.size(), state); }
} // namespace

void setUp() {}
void tearDown() {}

void test_each_state_reads_as_itself_and_no_other() {
    for (const char *state : {Starting, Confirmed, Stopped}) {
        TEST_ASSERT_EQUAL(std::strlen(Starting), std::strlen(state));
        for (const char *other : {Starting, Confirmed, Stopped}) TEST_ASSERT_EQUAL(state == other, reads(state, other));
    }
}

// What builds before fork #26 wrote.
void test_an_older_build_s_unpadded_states_still_read() {
    TEST_ASSERT_TRUE(reads("{\"profile\":2,\"state\":\"ok\"}", Confirmed));
    TEST_ASSERT_TRUE(reads("{\"profile\":2,\"state\":\"stopped\"}", Stopped));
    TEST_ASSERT_TRUE(reads("{\"profile\":2,\"state\":\"starting\"}", Starting));
}

void test_other_bytes_after_the_json_or_a_torn_state_do_not_read() {
    TEST_ASSERT_FALSE(reads("{\"profile\":2,\"state\":\"ok\"}ting\"}", Confirmed)); // "ok" over "starting", size kept.
    TEST_ASSERT_FALSE(reads("{\"profile\":2,\"state\":\"ok\"}     x", Confirmed));
    TEST_ASSERT_FALSE(reads("{\"profile\":2,\"state\":\"o", Confirmed));
    TEST_ASSERT_FALSE(reads("", Confirmed));
    TEST_ASSERT_FALSE(reads("{\"profile\":1,\"state\":\"ok\"}      ", Confirmed));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_each_state_reads_as_itself_and_no_other);
    RUN_TEST(test_an_older_build_s_unpadded_states_still_read);
    RUN_TEST(test_other_bytes_after_the_json_or_a_torn_state_do_not_read);
    return UNITY_END();
}
