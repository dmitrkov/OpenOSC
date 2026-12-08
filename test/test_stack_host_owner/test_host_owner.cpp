// Recovery's USB disk gives the medium to the host (BlockDevice::setOwner(Host)) and takes it back when the
// disk is detached (UsbMassStorage::stop, fork #66: also after a write that failed, with the host gone
// silent). A host write the NOR fails leaves its block in the cache: taking the medium back writes that
// block first, refuses while it cannot, and loses nothing when the NOR answers again. The power is cut
// after every count of NOR operations the write takes (test/support/ram_nor.hpp).
#include "nor_stack.hpp"
#include <cstdio>
#include <cstring>
#include <unity.h>

using openosc::MediaOwner;

namespace {
constexpr uint32_t Block = 100; // A data block of the protected volume (4 KiB sectors).
std::vector<uint8_t> formatted;
uint8_t written[4096], back[4096];

// The block as the medium has it for its local owner, on this stack or after a restart.
void assertKept(openosc::BlockDevice& disk, const char* where) {
    std::memset(back, 0, sizeof back);
    TEST_ASSERT_TRUE_MESSAGE(disk.read(Block, 1, back, MediaOwner::Local), where);
    TEST_ASSERT_EQUAL_UINT8_ARRAY_MESSAGE(written, back, sizeof written, where);
}
}

void setUp() {}
void tearDown() {}

void test_taking_the_medium_back_keeps_the_block_a_host_write_left() {
    unsigned failed = 0;
    for (int cut = 0;; ++cut) {
        char where[32];
        std::snprintf(where, sizeof where, "cut after %d", cut);
        test::nor.bytes = formatted;
        test::nor.restore();
        {
            test::Stack stack;
            TEST_ASSERT_TRUE_MESSAGE(stack.diskReady, where);
            TEST_ASSERT_TRUE_MESSAGE(stack.disk.setOwner(MediaOwner::Host), where);
            test::nor.operationsLeft = cut;
            const bool stored = stack.disk.write(Block, 1, written, MediaOwner::Host);
            if (!stored) {
                ++failed;
                // The detach while the NOR still fails: the block stays, and so does the owner.
                TEST_ASSERT_FALSE_MESSAGE(stack.disk.setOwner(MediaOwner::Local), where);
                TEST_ASSERT_TRUE_MESSAGE(stack.disk.owner() == MediaOwner::Host, where);
            }
            test::nor.restore();
            TEST_ASSERT_TRUE_MESSAGE(stack.disk.setOwner(MediaOwner::Local), where);
            TEST_ASSERT_TRUE_MESSAGE(stack.disk.owner() == MediaOwner::Local, where);
            assertKept(stack.disk, where);
            if (stored) break; // The write needs no more operations than this.
        }
        test::Stack restarted;
        TEST_ASSERT_TRUE_MESSAGE(restarted.diskReady, where);
        assertKept(restarted.disk, where);
    }
    TEST_ASSERT_GREATER_THAN_UINT(0, failed);
}

int main(int, char**) {
    UNITY_BEGIN();
    test::format();
    formatted = test::nor.bytes;
    for (unsigned i = 0; i < sizeof written; ++i) written[i] = uint8_t(i * 7 + 3);
    RUN_TEST(test_taking_the_medium_back_keeps_the_block_a_host_write_left);
    return UNITY_END();
}
