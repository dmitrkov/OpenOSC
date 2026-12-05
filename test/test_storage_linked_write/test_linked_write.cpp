// A cut while a temporary file is written (fork #19): with storage::writeLinked its chain stays linked
// to its directory entry, so the check finds a long chain (kept by a repair), not lost clusters.
#include "ram_disk.hpp"
#include "openosc/storage/fat/checker.hpp"
#include "openosc/storage/fat_write.hpp"
#include <memory>
#include <unity.h>

namespace {
struct Quiet : openosc::fat::Observer {
    void progress(const char*, uint32_t, uint32_t) override {}
} quiet;

// The disk as a cut leaves it: what FatFs has written so far, nothing it still holds.
openosc::fat::Report cutWhileWriting(unsigned chunks) {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    FIL file;
    TEST_ASSERT_EQUAL(FR_OK, f_open(&file, "/CAP00001.TMP", FA_CREATE_NEW | FA_WRITE));
    static uint8_t chunk[3000];
    for (unsigned i = 0; i < chunks; ++i) {
        UINT written = 0;
        std::memset(chunk, int(i), sizeof chunk);
        TEST_ASSERT_EQUAL(FR_OK, openosc::storage::writeLinked(file, chunk, sizeof chunk, written));
        TEST_ASSERT_EQUAL(sizeof chunk, written);
    }
    test::RamDisk cut;
    cut.bytes = disk.bytes;
    f_close(&file);
    test::unmount();
    auto checker = std::make_unique<openosc::fat::Checker>(cut, quiet);
    TEST_ASSERT_TRUE(checker->check());
    return checker->report();
}
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

void test_a_cut_after_many_clusters_leaves_a_long_chain_not_lost_clusters() {
    const auto r = cutWhileWriting(20); // About 15 clusters of 4 KiB.
    TEST_ASSERT_FALSE(r.blocked());
    TEST_ASSERT_EQUAL(0, r.lostClusters);
    TEST_ASSERT_EQUAL(1, r.files);
}

void test_a_cut_after_the_first_bytes_leaves_the_file_linked() {
    const auto r = cutWhileWriting(1);
    TEST_ASSERT_FALSE(r.blocked());
    TEST_ASSERT_EQUAL(0, r.lostClusters);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_cut_after_many_clusters_leaves_a_long_chain_not_lost_clusters);
    RUN_TEST(test_a_cut_after_the_first_bytes_leaves_the_file_linked);
    return UNITY_END();
}
