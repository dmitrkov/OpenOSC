// FAT12 entries that cross a 4 KiB sector boundary (fork #20): FatFs updates such an entry with two sector
// flushes, so a cut between them leaves half of it; no journal makes the pair atomic. While its cluster is
// free, the entry is marked bad: FatFs never allocates it.
#include "ram_disk.hpp"
#include "openosc/storage/fat/checker.hpp"
#include <memory>
#include <unity.h>

using openosc::fat::Volume;

namespace {
struct Quiet : openosc::fat::Observer {
    void progress(const char*, uint32_t, uint32_t) override {}
} quiet;
// The protected 14 MiB volume's split entry: FAT12 at 1.5 bytes an entry, 4096-byte sectors.
// Entry n starts at byte n + n/2: 2730 + 1365 = 4095, the last byte of FAT sector 0.
constexpr uint32_t Split = 2730;
uint32_t entry(test::RamDisk& disk, uint32_t cluster) {
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    uint32_t value;
    TEST_ASSERT_TRUE(volume.entry(cluster, value));
    return value;
}
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

void test_a_free_split_entry_is_marked_bad() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    TEST_ASSERT_EQUAL(12, volume.geometry().bits);
    TEST_ASSERT_TRUE(volume.geometry().clusters + 2 > Split);
    TEST_ASSERT_EQUAL(0, entry(disk, Split));
    unsigned marked = 0;
    TEST_ASSERT_TRUE(volume.reserveSplitEntries(marked));
    TEST_ASSERT_EQUAL(1, marked);
    TEST_ASSERT_EQUAL_HEX(0xff7, entry(disk, Split));
    auto checker = std::make_unique<openosc::fat::Checker>(disk, quiet);
    TEST_ASSERT_TRUE(checker->check());
    TEST_ASSERT_EQUAL(1, checker->report().badClusters);
    TEST_ASSERT_EQUAL(0, checker->report().lostClusters); // A bad cluster is no lost one.
    TEST_ASSERT_FALSE(checker->report().blocked());
}

// A volume filled to the last cluster never takes the marked one.
void test_fatfs_never_allocates_the_marked_cluster() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    {
        Volume volume(disk);
        unsigned marked = 0;
        TEST_ASSERT_TRUE(volume.open() && volume.reserveSplitEntries(marked));
    }
    TEST_ASSERT_TRUE(test::mount(disk));
    FIL file;
    TEST_ASSERT_EQUAL(FR_OK, f_open(&file, "/FILL.BIN", FA_CREATE_NEW | FA_WRITE));
    static uint8_t chunk[4096];
    for (UINT written = sizeof chunk; written == sizeof chunk;)
        TEST_ASSERT_EQUAL(FR_OK, f_write(&file, chunk, sizeof chunk, &written));
    TEST_ASSERT_EQUAL(FR_OK, f_close(&file));
    TEST_ASSERT_TRUE(test::unmount());
    TEST_ASSERT_EQUAL_HEX(0xff7, entry(disk, Split));
}

// A split entry in use stays as it is: only a free cluster can be taken out of use.
void test_a_split_entry_in_use_is_left_alone() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    TEST_ASSERT_TRUE(volume.setEntry(0, Split, 0xfff) && volume.finish());
    unsigned marked = 0;
    TEST_ASSERT_TRUE(volume.reserveSplitEntries(marked));
    TEST_ASSERT_EQUAL(0, marked);
    TEST_ASSERT_EQUAL_HEX(0xfff, entry(disk, Split));
}

// The mark is itself a two-sector write: the second sector's half first (0xF00, no cluster on this
// volume), then the first's. A cut between them leaves 0xF00: read as a mark, not as a lost link, and
// finished by the next reservation.
void test_a_mark_cut_halfway_is_finished_not_damage() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    {
        Volume volume(disk);
        TEST_ASSERT_TRUE(volume.open());
        disk.writesLeft = 1; // The cut after the first sector write.
        unsigned marked = 0;
        volume.reserveSplitEntries(marked);
        disk.writesLeft = -1;
    }
    TEST_ASSERT_EQUAL_HEX(0xf00, entry(disk, Split));
    auto checker = std::make_unique<openosc::fat::Checker>(disk, quiet);
    TEST_ASSERT_TRUE(checker->check());
    TEST_ASSERT_FALSE(checker->report().blocked());
    TEST_ASSERT_EQUAL(0, checker->report().lostClusters);
    Volume volume(disk);
    unsigned marked = 0;
    TEST_ASSERT_TRUE(volume.open() && volume.reserveSplitEntries(marked));
    TEST_ASSERT_EQUAL_HEX(0xff7, entry(disk, Split));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_free_split_entry_is_marked_bad);
    RUN_TEST(test_fatfs_never_allocates_the_marked_cluster);
    RUN_TEST(test_a_split_entry_in_use_is_left_alone);
    RUN_TEST(test_a_mark_cut_halfway_is_finished_not_damage);
    return UNITY_END();
}
