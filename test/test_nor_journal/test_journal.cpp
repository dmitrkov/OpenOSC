// The NOR block journal on a volume the PC changed outside it (fork #25). Windows renaming the volume in
// the factory USB mode rewrites the BPB label (bytes 43-53): the marker's fingerprint of the boot sector
// no longer matches, and the journal was left off for good, every write unprotected. A volume that still
// has the protected layout is taken over again; one of another layout stays off.
#include "ram_disk.hpp"
#include "ram_nor.hpp"
#include "openosc/storage/block_journal.hpp"
#include <cstring>
#include <unity.h>

using openosc::BlockJournal;
using openosc::NorFlash;

namespace {
constexpr uint32_t Volume = BlockJournal::StockDiskBytes;
constexpr uint32_t LabelOffset = 43, LabelBytes = 11; // BS_VolLab of the FAT12/16 extended BPB.
alignas(4) uint8_t scratch[BlockJournal::BlockBytes];

// Recovery's protected format (test::format) on the NOR, the journal enabled on it (FORMAT's end).
void protectedVolume() {
    test::nor = {};
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    std::memcpy(test::nor.bytes.data(), disk.bytes.data(), Volume);
    NorFlash nor;
    TEST_ASSERT_TRUE(nor.initialize());
    BlockJournal journal(nor);
    TEST_ASSERT_TRUE(journal.enable());
}
void rename(const char *label) { std::memcpy(&test::nor.bytes[LabelOffset], label, LabelBytes); }
bool openJournal(bool &active, const char **error = nullptr) {
    NorFlash nor;
    nor.initialize();
    BlockJournal journal(nor);
    const bool opened = journal.open(scratch);
    active = journal.active();
    if (error) *error = journal.error();
    return opened;
}
std::vector<uint8_t> volume() { return {test::nor.bytes.begin(), test::nor.bytes.begin() + Volume}; }
} // namespace

void setUp() {}
void tearDown() {}

void test_a_volume_renamed_on_the_pc_keeps_its_journal() {
    protectedVolume();
    rename("WINDOWS    ");
    bool active = false;
    TEST_ASSERT_TRUE(openJournal(active));
    TEST_ASSERT_TRUE(active);
    TEST_ASSERT_TRUE(openJournal(active)); // Taken over for good: the next start needs nothing more.
    TEST_ASSERT_TRUE(active);
}

void test_a_volume_of_another_layout_stays_without_the_journal() {
    protectedVolume();
    test::nor.bytes[11] = 0x00; // 512-byte sectors: not the protected format.
    test::nor.bytes[12] = 0x02;
    const auto before = volume();
    bool active = true;
    TEST_ASSERT_TRUE(openJournal(active));
    TEST_ASSERT_FALSE(active);
    TEST_ASSERT_TRUE(volume() == before);
}

// A write cut before its block was rewritten, then the PC changed the volume: the record is not replayed
// over what the PC may have written (the same unprotected volume as before, now journaled again).
void test_an_unfinished_write_is_not_replayed_on_a_renamed_volume() {
    protectedVolume();
    constexpr uint32_t Target = 100 * BlockJournal::BlockBytes;
    const std::vector<uint8_t> old(test::nor.bytes.begin() + Target, test::nor.bytes.begin() + Target + BlockJournal::BlockBytes);
    {
        NorFlash nor;
        nor.initialize();
        BlockJournal journal(nor);
        TEST_ASSERT_TRUE(journal.open(scratch));
        TEST_ASSERT_TRUE(journal.active());
        static uint8_t data[BlockJournal::BlockBytes];
        std::memset(data, 0x5a, sizeof data);
        // The slot's erase, its 16 pages and the record: then the cut, before the target's erase.
        test::nor.operationsLeft = 1 + 1 + 16 + 1;
        TEST_ASSERT_FALSE(journal.write(Target, data));
        test::nor.operationsLeft = -1;
    }
    rename("WINDOWS    ");
    bool active = false;
    TEST_ASSERT_TRUE(openJournal(active));
    TEST_ASSERT_TRUE(active);
    TEST_ASSERT_TRUE(std::equal(old.begin(), old.end(), test::nor.bytes.begin() + Target));
}

// The same cut on a volume nobody changed: the journal finishes the write (as before).
void test_an_unfinished_write_is_replayed_on_an_unchanged_volume() {
    protectedVolume();
    constexpr uint32_t Target = 100 * BlockJournal::BlockBytes;
    static uint8_t data[BlockJournal::BlockBytes];
    std::memset(data, 0x5a, sizeof data);
    {
        NorFlash nor;
        nor.initialize();
        BlockJournal journal(nor);
        TEST_ASSERT_TRUE(journal.open(scratch));
        test::nor.operationsLeft = 1 + 1 + 16 + 1;
        TEST_ASSERT_FALSE(journal.write(Target, data));
        test::nor.operationsLeft = -1;
    }
    bool active = false;
    TEST_ASSERT_TRUE(openJournal(active));
    TEST_ASSERT_TRUE(active);
    TEST_ASSERT_EQUAL_MEMORY(data, &test::nor.bytes[Target], sizeof data);
}

// A cut at any step of the takeover: the next start finishes it, and the volume is as the PC left it.
void test_a_cut_during_the_takeover_is_finished_at_the_next_start() {
    for (int cut = 0; cut < 12; ++cut) {
        protectedVolume();
        rename("WINDOWS    ");
        const auto before = volume();
        test::nor.operationsLeft = cut;
        bool active = false;
        openJournal(active);
        test::nor.operationsLeft = -1;
        const char *error = nullptr;
        TEST_ASSERT_TRUE_MESSAGE(openJournal(active, &error), error ? error : "open failed");
        TEST_ASSERT_TRUE_MESSAGE(active, "journal off after a cut");
        TEST_ASSERT_TRUE(volume() == before);
        TEST_ASSERT_TRUE(openJournal(active));
        TEST_ASSERT_TRUE(active);
    }
}

// FORMAT cut between its marker and the new BPB: still reported, never taken over.
void test_an_interrupted_format_is_still_reported() {
    protectedVolume();
    {
        NorFlash nor;
        nor.initialize();
        BlockJournal journal(nor);
        TEST_ASSERT_TRUE(journal.prepareFormat());
    }
    bool active = true;
    const char *error = nullptr;
    TEST_ASSERT_FALSE(openJournal(active, &error));
    TEST_ASSERT_FALSE(active);
    TEST_ASSERT_EQUAL_STRING("FORMAT INTERRUPTED. FORMAT DISK AGAIN", error);
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_a_volume_renamed_on_the_pc_keeps_its_journal);
    RUN_TEST(test_a_volume_of_another_layout_stays_without_the_journal);
    RUN_TEST(test_an_unfinished_write_is_not_replayed_on_a_renamed_volume);
    RUN_TEST(test_an_unfinished_write_is_replayed_on_an_unchanged_volume);
    RUN_TEST(test_a_cut_during_the_takeover_is_finished_at_the_next_start);
    RUN_TEST(test_an_interrupted_format_is_still_reported);
    return UNITY_END();
}
