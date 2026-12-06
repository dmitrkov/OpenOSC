// A data file (the DMM log and session: FatDataFile with whole-sector writes, fork #26) on the whole
// storage stack (test/support/nor_stack.hpp). Its commit flushes the sector it holds, syncs, closes,
// reads the .TMP back against the CRC and renames it. A power cut anywhere in that, torn or not, leaves
// one of the two names on the next start: the final file whole, or the .TMP with at least what the last
// sync() published, its bytes the ones written. cancel(true) (an I/O error, a shutdown) keeps every byte
// written, the ones still in the sector buffer too.
#include "nor_stack.hpp"
#include "openosc/data/fat_file.hpp"
#include "openosc/data/memory.hpp"
#include "openosc/storage/directories.hpp"
#include "openosc/storage/layout.hpp"
#include "lvgl.h"
#include <cstdio>
#include <unity.h>

using openosc::DataStatus;
using openosc::FatDataFile;
using openosc::storage::Layout;

namespace {
constexpr const char *Final = "/openosc/LOGS/DMM00001.CSV", *Temporary = "/openosc/LOGS/DMM00001.TMP";
constexpr size_t Synced = 10000, Total = 13000; // Not whole sectors: the buffer holds a tail at each step.
std::vector<uint8_t> formatted;

uint8_t pattern(size_t i) { return uint8_t(i * 7 + (i >> 9)); }
void write(FatDataFile &file, size_t from, size_t to) {
    std::vector<uint8_t> bytes(to - from);
    for (size_t i = from; i < to; ++i) bytes[i - from] = pattern(i);
    TEST_ASSERT_TRUE(file.write(bytes.data(), bytes.size()));
}
void matches(const std::vector<uint8_t> &bytes, const char *where = "") {
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (bytes[i] == pattern(i)) continue;
        char message[96];
        std::snprintf(message, sizeof message, "byte %zu not the writer's (%s)", i, where);
        TEST_FAIL_MESSAGE(message);
    }
}
uint32_t heapUsed() {
    openosc::MemorySnapshot heap;
    TEST_ASSERT_TRUE(openosc::GuiHeap::read(heap));
    return heap.used;
}
// A file written to Synced, synced, then to Total; its commit cut after `cut` NOR operations (-1: none).
// The NOR operations the commit took.
unsigned commitCut(int cut, bool torn) {
    test::nor.bytes = formatted;
    test::nor.restore();
    test::nor.torn = torn;
    unsigned operations = 0;
    {
        auto stack = test::mounted();
        FatDataFile file(stack->fs, true);
        TEST_ASSERT_TRUE(file.begin(Layout::Logs, "DMM", "CSV", 0));
        write(file, 0, Synced);
        TEST_ASSERT_TRUE(file.sync());
        write(file, Synced, Total);
        const unsigned before = test::nor.operations;
        test::nor.operationsLeft = cut;
        const bool committed = file.commit();
        operations = test::nor.operations - before;
        if (cut < 0) TEST_ASSERT_TRUE(committed);
    } // The file and the stack go with the power still off.
    test::nor.restore();
    return operations;
}
} // namespace

void setUp() {
    if (formatted.empty()) {
        test::format();
        formatted = test::nor.bytes;
    }
    test::nor.restore(); // Whatever cut an earlier test left.
    test::nor.torn = false;
}
void tearDown() {}

void test_a_commit_publishes_the_whole_file() {
    commitCut(-1, false);
    auto stack = test::mounted();
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(test::readFile(Final, bytes));
    TEST_ASSERT_EQUAL_UINT32(Total, bytes.size());
    matches(bytes);
    TEST_ASSERT_FALSE(test::readFile(Temporary, bytes));
}

void test_a_cut_anywhere_in_the_commit_keeps_the_synced_bytes() {
    const unsigned operations = commitCut(-1, false);
    TEST_ASSERT_GREATER_THAN_UINT(2, operations);
    for (const bool torn : {false, true}) {
        for (unsigned cut = 0; cut < operations; ++cut) {
            commitCut(int(cut), torn);
            auto stack = test::mounted();
            std::vector<uint8_t> finished, staged;
            const bool final = test::readFile(Final, finished), temporary = test::readFile(Temporary, staged);
            char where[48];
            std::snprintf(where, sizeof where, "cut %u of %u, torn %d", cut, operations, int(torn));
            TEST_ASSERT_TRUE_MESSAGE(final != temporary, where); // One name, never both or none.
            if (final) {
                TEST_ASSERT_EQUAL_UINT32_MESSAGE(Total, finished.size(), where);
                matches(finished, where);
            } else {
                TEST_ASSERT_TRUE_MESSAGE(staged.size() >= Synced && staged.size() <= Total, where);
                matches(staged, where);
            }
        }
    }
}

// The bytes still in the sector buffer reach the kept .TMP.
void test_a_kept_temporary_has_every_byte_written() {
    test::nor.bytes = formatted;
    {
        auto stack = test::mounted();
        FatDataFile file(stack->fs, true);
        const uint32_t used = heapUsed();
        TEST_ASSERT_TRUE(file.begin(Layout::Logs, "DMM", "CSV", 0));
        TEST_ASSERT_TRUE_MESSAGE(heapUsed() >= used + 4096, "no sector buffer: the tail would not wait in it");
        write(file, 0, 5000); // One sector and a tail the buffer holds.
        file.cancel(true);
        TEST_ASSERT_EQUAL(int(DataStatus::Ok), int(file.status()));
    }
    auto stack = test::mounted();
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE(test::readFile(Temporary, bytes));
    TEST_ASSERT_EQUAL_UINT32(5000, bytes.size());
    matches(bytes);
}

// A new file takes the highest number in the folder plus one (fork #29): a deleted number is not taken
// again, a file of another extension and the .TMP of a cut write count too.
void test_a_new_file_takes_the_highest_number_plus_one() {
    test::nor.bytes = formatted;
    auto stack = test::mounted();
    TEST_ASSERT_EQUAL(FR_OK, openosc::storage::ensureDirectory(Layout::Logs));
    for (const char *path : {"/openosc/LOGS/DMM00002.CSV", "/openosc/LOGS/DMM00006.TXT", "/openosc/LOGS/SES00040.CSV"})
        TEST_ASSERT_TRUE_MESSAGE(test::writeFile(path, "x", 1), path);
    FatDataFile file(stack->fs);
    TEST_ASSERT_TRUE(file.begin(Layout::Logs, "DMM", "CSV", 0));
    TEST_ASSERT_EQUAL_STRING("/openosc/LOGS/DMM00007.CSV", file.path()); // Not the free DMM00001.
    file.cancel(true); // DMM00007.TMP stays, as after a cut.
    TEST_ASSERT_TRUE(file.begin(Layout::Logs, "DMM", "CSV", 0));
    TEST_ASSERT_EQUAL_STRING("/openosc/LOGS/DMM00008.CSV", file.path());
    file.cancel();
}
// After the last number the next one starts from 1 again, the first free one.
void test_after_the_last_number_the_first_free_one() {
    test::nor.bytes = formatted;
    auto stack = test::mounted();
    TEST_ASSERT_EQUAL(FR_OK, openosc::storage::ensureDirectory(Layout::Logs));
    for (const char *path : {"/openosc/LOGS/DMM00001.CSV", "/openosc/LOGS/DMM99999.CSV"})
        TEST_ASSERT_TRUE_MESSAGE(test::writeFile(path, "x", 1), path);
    FatDataFile file(stack->fs);
    TEST_ASSERT_TRUE(file.begin(Layout::Logs, "DMM", "CSV", 0));
    TEST_ASSERT_EQUAL_STRING("/openosc/LOGS/DMM00002.CSV", file.path());
    file.cancel();
}

int main(int, char **) {
    lv_init(); // The heap the file spares its sector buffer from (GuiHeap::spare).
    UNITY_BEGIN();
    RUN_TEST(test_a_commit_publishes_the_whole_file);
    RUN_TEST(test_a_cut_anywhere_in_the_commit_keeps_the_synced_bytes);
    RUN_TEST(test_a_kept_temporary_has_every_byte_written);
    RUN_TEST(test_a_new_file_takes_the_highest_number_plus_one);
    RUN_TEST(test_after_the_last_number_the_first_free_one);
    return UNITY_END();
}
