// The NOR block journal on a volume the PC changed outside it (fork #25). Windows renaming the volume in
// the factory USB mode rewrites the BPB label (bytes 43-53): the marker's fingerprint of the boot sector
// no longer matched, and the journal was left off for good, every write unprotected. The label is now
// outside the fingerprint; a volume whose boot sector changed otherwise (its serial number here) but
// still has the protected layout is taken over again; one of another layout stays off. Power cuts stop
// an erase or a program outright or, `torn`, half done (test/support/ram_nor.hpp).
#include "ram_disk.hpp"
#include "ram_nor.hpp"
#include "openosc/storage/block_journal.hpp"
#include "openosc/update/crc32.hpp"
#include <cstring>
#include <unity.h>

using openosc::BlockJournal;
using openosc::NorFlash;

namespace {
constexpr uint32_t Volume = BlockJournal::StockDiskBytes, Block = BlockJournal::BlockBytes;
constexpr uint32_t LabelOffset = 43, LabelBytes = 11; // BS_VolLab of the FAT12/16 extended BPB.
constexpr uint32_t Target = 100 * Block;              // A data block of the empty volume.
alignas(4) uint8_t scratch[Block];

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
// Another change of the boot sector outside the journal: its serial number (BS_VolID, bytes 39-42).
void changeSerial(uint8_t serial) { test::nor.bytes[39] = serial; }
bool openJournal(bool &active, const char **error = nullptr) {
    NorFlash nor;
    nor.initialize();
    BlockJournal journal(nor);
    const bool opened = journal.open(scratch);
    active = journal.active();
    if (error) *error = journal.error();
    return opened;
}
// `count` journaled writes of whole blocks after Target: the slots in use, around the ring past 32.
void journaledWrites(unsigned count) {
    NorFlash nor;
    nor.initialize();
    BlockJournal journal(nor);
    TEST_ASSERT_TRUE(journal.open(scratch));
    TEST_ASSERT_TRUE(journal.active());
    static uint8_t data[Block];
    for (unsigned i = 0; i < count; ++i) {
        std::memset(data, int(i + 1), sizeof data);
        TEST_ASSERT_TRUE(journal.write(Target + (i % 8 + 1) * Block, data));
    }
}
std::vector<uint8_t> volume() { return {test::nor.bytes.begin(), test::nor.bytes.begin() + Volume}; }
// The journal on and taken over for good: a start erases nothing, and a write reaches its block.
void journalWorks() {
    bool active = false;
    const unsigned erases = test::nor.erases;
    TEST_ASSERT_TRUE(openJournal(active));
    TEST_ASSERT_TRUE_MESSAGE(active, "journal off");
    TEST_ASSERT_EQUAL_MESSAGE(erases, test::nor.erases, "the start took the journal over again");
    NorFlash nor;
    nor.initialize();
    BlockJournal journal(nor);
    TEST_ASSERT_TRUE(journal.open(scratch));
    static uint8_t data[Block];
    std::memset(data, 0xa5, sizeof data);
    TEST_ASSERT_TRUE(journal.write(Target, data));
    TEST_ASSERT_EQUAL_MEMORY(data, &test::nor.bytes[Target], Block);
}
// A start that takes the renamed volume over, cut after `cut` erases and programs (`torn`: the next one
// half done); its operation count when the cut never came.
unsigned cutTakeover(int cut, bool torn) {
    test::nor.operationsLeft = cut;
    test::nor.torn = torn;
    const unsigned before = test::nor.operations;
    bool active = false;
    openJournal(active);
    const unsigned done = test::nor.operations - before;
    test::nor.restore();
    test::nor.torn = false;
    return done;
}
} // namespace

void setUp() {}
void tearDown() {}

// The label is not in the fingerprint: a renamed volume keeps its journal as it is, nothing taken over.
void test_a_volume_renamed_on_the_pc_keeps_its_journal() {
    protectedVolume();
    rename("WINDOWS    ");
    journalWorks();
}

// A marker an earlier build wrote (its fingerprint with the label): still the volume's own.
void test_a_marker_with_the_label_in_its_fingerprint_still_matches() {
    protectedVolume();
    constexpr uint32_t Marker = BlockJournal::MarkerAddress + 256; // The volume marker's copy (CompleteOffset).
    uint8_t boot[512];
    std::memcpy(boot, test::nor.bytes.data(), sizeof boot);
    boot[37] &= ~3; // The FAT state bits stay out, as ever.
    uint32_t marker[4] = {0x4a53434f, 1, openosc::Crc32::compute(boot, sizeof boot), 0}; // OCSJ, version 1.
    marker[3] = openosc::Crc32::compute(marker, 12);
    std::memset(&test::nor.bytes[Marker - 256], 0xff, Block);
    std::memcpy(&test::nor.bytes[Marker], marker, sizeof marker);
    journalWorks();
}

// A write cut before its block was rewritten, then the volume renamed: the journal finishes the write.
void test_an_unfinished_write_is_replayed_on_a_renamed_volume() {
    protectedVolume();
    static uint8_t data[Block];
    std::memset(data, 0x5a, sizeof data);
    {
        NorFlash nor;
        nor.initialize();
        BlockJournal journal(nor);
        TEST_ASSERT_TRUE(journal.open(scratch));
        test::nor.operationsLeft = 1 + 1 + 16 + 1;
        TEST_ASSERT_FALSE(journal.write(Target, data));
        test::nor.restore();
    }
    rename("WINDOWS    ");
    bool active = false;
    TEST_ASSERT_TRUE(openJournal(active));
    TEST_ASSERT_TRUE(active);
    TEST_ASSERT_EQUAL_MEMORY(data, &test::nor.bytes[Target], Block);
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

// A write cut before its block was rewritten, then the PC changed the boot sector otherwise: the record
// is not replayed over what the PC may have written (the same unprotected volume as before, now
// journaled again).
void test_an_unfinished_write_is_not_replayed_on_a_volume_changed_otherwise() {
    protectedVolume();
    const std::vector<uint8_t> old(test::nor.bytes.begin() + Target, test::nor.bytes.begin() + Target + Block);
    {
        NorFlash nor;
        nor.initialize();
        BlockJournal journal(nor);
        TEST_ASSERT_TRUE(journal.open(scratch));
        static uint8_t data[Block];
        std::memset(data, 0x5a, sizeof data);
        // The slot's erase, its 16 pages and the record: then the cut, before the target's erase.
        test::nor.operationsLeft = 1 + 1 + 16 + 1;
        TEST_ASSERT_FALSE(journal.write(Target, data));
        test::nor.restore();
    }
    changeSerial(0x42);
    bool active = false;
    TEST_ASSERT_TRUE(openJournal(active));
    TEST_ASSERT_TRUE(active);
    TEST_ASSERT_TRUE(std::equal(old.begin(), old.end(), test::nor.bytes.begin() + Target));
}

// The same cut on a volume nobody changed: the journal finishes the write (as before).
void test_an_unfinished_write_is_replayed_on_an_unchanged_volume() {
    protectedVolume();
    static uint8_t data[Block];
    std::memset(data, 0x5a, sizeof data);
    {
        NorFlash nor;
        nor.initialize();
        BlockJournal journal(nor);
        TEST_ASSERT_TRUE(journal.open(scratch));
        test::nor.operationsLeft = 1 + 1 + 16 + 1;
        TEST_ASSERT_FALSE(journal.write(Target, data));
        test::nor.restore();
    }
    bool active = false;
    TEST_ASSERT_TRUE(openJournal(active));
    TEST_ASSERT_TRUE(active);
    TEST_ASSERT_EQUAL_MEMORY(data, &test::nor.bytes[Target], Block);
}

// A cut at any step of the takeover of a journal in use (its slots around the ring), the step stopped
// outright or half done: the next start finishes it, the volume is as the PC left it, and the journal
// works from then on.
void test_a_cut_during_the_takeover_is_finished_at_the_next_start() {
    protectedVolume();
    journaledWrites(40);
    changeSerial(0x42);
    const unsigned steps = cutTakeover(-1, false);
    TEST_ASSERT_GREATER_THAN(32, steps); // The used slots' erases, the intent, the marker.
    for (int torn = 0; torn < 2; ++torn) {
        for (unsigned cut = 0; cut <= steps; ++cut) {
            protectedVolume();
            journaledWrites(40);
            changeSerial(0x42);
            const auto before = volume();
            cutTakeover(int(cut), torn);
            const char *error = nullptr;
            bool active = false;
            TEST_ASSERT_TRUE_MESSAGE(openJournal(active, &error), error ? error : "open failed");
            TEST_ASSERT_TRUE_MESSAGE(active, "journal off after a cut");
            TEST_ASSERT_TRUE(volume() == before);
            journalWorks();
        }
    }
}

// A cut after the marker's erase, then the boot sector changed again before the next start: the intent
// no longer names it, yet the journal is taken over, and a cut at any step of that leaves it on too.
void test_a_volume_changed_again_after_a_cut_takeover_keeps_its_journal() {
    for (int torn = 0; torn < 2; ++torn) {
        for (int second = 0; second < 12; ++second) {
            protectedVolume();
            changeSerial(0x42);
            cutTakeover(2, false); // The intent and the marker's erase: then the cut.
            changeSerial(0x43);
            const auto before = volume();
            cutTakeover(second, torn);
            const char *error = nullptr;
            bool active = false;
            TEST_ASSERT_TRUE_MESSAGE(openJournal(active, &error), error ? error : "open failed");
            TEST_ASSERT_TRUE_MESSAGE(active, "journal off after a second change");
            TEST_ASSERT_TRUE(volume() == before);
            journalWorks();
        }
    }
}

// A takeover that cannot write (a worn marker block): the volume still mounts, without the journal,
// as before the takeover existed; the error says why.
void test_a_takeover_that_fails_leaves_the_volume_usable_without_the_journal() {
    protectedVolume();
    changeSerial(0x42);
    test::nor.operationsLeft = 0; // Every erase and program fails from here.
    bool active = true;
    const char *error = nullptr;
    TEST_ASSERT_TRUE(openJournal(active, &error));
    TEST_ASSERT_FALSE(active);
    TEST_ASSERT_NOT_NULL(error);
    test::nor.restore();
}

// FORMAT cut between its marker and the new BPB: still reported, never taken over.
void test_an_interrupted_format_is_still_reported() {
    protectedVolume();
    {
        NorFlash nor;
        nor.initialize();
        BlockJournal journal(nor);
        journal.disarm();
        TEST_ASSERT_TRUE(journal.markFormat());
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
    RUN_TEST(test_a_marker_with_the_label_in_its_fingerprint_still_matches);
    RUN_TEST(test_an_unfinished_write_is_replayed_on_a_renamed_volume);
    RUN_TEST(test_a_volume_of_another_layout_stays_without_the_journal);
    RUN_TEST(test_an_unfinished_write_is_not_replayed_on_a_volume_changed_otherwise);
    RUN_TEST(test_an_unfinished_write_is_replayed_on_an_unchanged_volume);
    RUN_TEST(test_a_cut_during_the_takeover_is_finished_at_the_next_start);
    RUN_TEST(test_a_volume_changed_again_after_a_cut_takeover_keeps_its_journal);
    RUN_TEST(test_a_takeover_that_fails_leaves_the_volume_usable_without_the_journal);
    RUN_TEST(test_an_interrupted_format_is_still_reported);
    return UNITY_END();
}
