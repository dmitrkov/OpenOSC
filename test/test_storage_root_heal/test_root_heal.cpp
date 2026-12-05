// The root heals itself at every start (fork issue #15). The factory boot rewrites the 4 KiB root sector
// that holds the label (f_setlabel); a cut there erases it, and /openosc's entry went with it on
// 2026-12-05. healRoot() links the lost /openosc back, keeps its entry out of the label's sector so the
// next such cut spares it, and refuses (Damaged) where it cannot tell which tree is /openosc.
#include "ram_disk.hpp"
#include "openosc/storage/fat/checker.hpp"
#include <cstdio>
#include <memory>
#include <unity.h>

using openosc::fat::Checker;
using openosc::fat::RootHeal;
using openosc::fat::Volume;

namespace {
struct Quiet : openosc::fat::Observer {
    void progress(const char*, uint32_t, uint32_t) override {}
} quiet;

const char Settings[] = "{\"display\":{\"language\":\"uk\"}}";
const char* const Stock[] = {"FIRMWARE", "APPLICATION", "LOG", "PIC", "DATA"};

void stockFolders() {
    for (const char* name : Stock) {
        const FRESULT result = f_mkdir(name);
        TEST_ASSERT_TRUE(result == FR_OK || result == FR_EXIST);
    }
}
void tree(const char* root) {
    char path[32];
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir(root));
    for (const char* folder : {"UPDATE", "SETTINGS", "UI", "SETCOPY"}) {
        std::snprintf(path, sizeof path, "%s/%s", root, folder);
        TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    }
    std::snprintf(path, sizeof path, "%s/SETTINGS/settings.json", root);
    TEST_ASSERT_TRUE(test::writeFile(path, Settings, sizeof Settings - 1));
}
// A factory boot and the first OpenOSC start on a new volume: label, stock folders, /openosc, all in
// the first root sector.
void install(test::RamDisk& disk) {
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    stockFolders();
    tree("/openosc");
    TEST_ASSERT_TRUE(test::unmount());
}
struct Root {
    uint32_t first = 0, sectors = 0;
};
Root root(test::RamDisk& disk) {
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    return {volume.geometry().rootSector, volume.geometry().rootSectors};
}
// The root sector that holds the entry `name` (8.3, space padded), or -1.
int sectorOf(test::RamDisk& disk, const char (&name)[12], uint8_t attrMask = 0x18, uint8_t attr = 0x10) {
    const Root r = root(disk);
    for (uint32_t s = 0; s < r.sectors; ++s) {
        const uint8_t* sector = disk.sector(r.first + s);
        for (unsigned i = 0; i < 128; ++i)
            if (sector[i * 32] != 0xe5 && !std::memcmp(sector + i * 32, name, 11) && (sector[i * 32 + 11] & attrMask) == attr) return int(s);
    }
    return -1;
}
int labelSector(test::RamDisk& disk) { return sectorOf(disk, "FLASH      ", 0x08, 0x08); }
void tearLabelSector(test::RamDisk& disk) {
    std::memset(disk.sector(root(disk).first + labelSector(disk)), 0xff, test::RamDisk::SectorBytes);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_setlabel("FLASH"));
    stockFolders();
    TEST_ASSERT_TRUE(test::unmount());
}
RootHeal heal(test::RamDisk& disk, bool expectOk = true) {
    auto checker = std::make_unique<Checker>(disk, quiet);
    RootHeal result = RootHeal::None;
    const bool ok = checker->healRoot(result);
    if (expectOk) TEST_ASSERT_TRUE_MESSAGE(ok, checker->error() ? checker->error() : "heal failed");
    return result;
}
void assertSettings() {
    std::vector<uint8_t> data;
    TEST_ASSERT_TRUE(test::readFile("/openosc/SETTINGS/settings.json", data));
    TEST_ASSERT_EQUAL(sizeof Settings - 1, data.size());
    TEST_ASSERT_EQUAL_MEMORY(Settings, data.data(), data.size());
}
void assertHealthy(test::RamDisk& disk) {
    auto checker = std::make_unique<Checker>(disk, quiet);
    TEST_ASSERT_TRUE(checker->check());
    TEST_ASSERT_FALSE(checker->report().blocked());
    TEST_ASSERT_FALSE(checker->report().rootBesideLabel);
    TEST_ASSERT_TRUE(test::mount(disk));
    assertSettings();
    TEST_ASSERT_TRUE(test::unmount());
    TEST_ASSERT_TRUE(sectorOf(disk, "OPENOSC    ") >= 0);
    TEST_ASSERT_NOT_EQUAL(labelSector(disk), sectorOf(disk, "OPENOSC    "));
}
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

void test_a_new_volume_moves_openosc_out_of_the_label_sector() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_EQUAL(labelSector(disk), sectorOf(disk, "OPENOSC    "));
    TEST_ASSERT_EQUAL(RootHeal::Moved, heal(disk));
    assertHealthy(disk);
    TEST_ASSERT_EQUAL(RootHeal::None, heal(disk)); // Once is enough.
}

void test_the_moved_entry_survives_the_next_torn_label_sector() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_EQUAL(RootHeal::Moved, heal(disk));
    tearLabelSector(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    assertSettings(); // Nothing to heal: the cut erased only what the factory boot makes again.
    TEST_ASSERT_TRUE(test::unmount());
}

void test_a_torn_label_sector_brings_openosc_back() {
    test::RamDisk disk;
    install(disk);
    tearLabelSector(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat("/openosc", nullptr));
    TEST_ASSERT_TRUE(test::unmount());
    TEST_ASSERT_EQUAL(RootHeal::Restored, heal(disk));
    assertHealthy(disk);
}

void test_two_lost_candidates_are_left_alone() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    tree("/OLD");
    TEST_ASSERT_TRUE(test::unmount());
    tearLabelSector(disk); // OLD's entry shared the sector: two lost trees look like /openosc.
    const std::vector<uint8_t> image = disk.bytes;
    TEST_ASSERT_EQUAL(RootHeal::Damaged, heal(disk));
    TEST_ASSERT_TRUE(image == disk.bytes);
}

void test_a_blocked_volume_is_left_alone() {
    test::RamDisk disk;
    install(disk);
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    uint32_t free = 2, value = 1;
    while (value) TEST_ASSERT_TRUE(volume.entry(++free, value));
    const uint32_t lost = free;
    while (true) { TEST_ASSERT_TRUE(volume.entry(++free, value)); if (!value) break; }
    TEST_ASSERT_TRUE(volume.setEntry(0, lost, free) && volume.finish()); // A lost cluster into a free one.
    const std::vector<uint8_t> image = disk.bytes;
    TEST_ASSERT_EQUAL(RootHeal::Damaged, heal(disk));
    TEST_ASSERT_TRUE(image == disk.bytes);
}

void test_a_volume_without_openosc_and_nothing_lost_is_a_new_install() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_EQUAL(RootHeal::None, heal(disk));
}

// A cut after any write of the heal: the next start finishes it, and /openosc is never listed twice.
void test_a_cut_during_the_move_is_finished_at_the_next_start() {
    for (int writes = 0; writes < 3; ++writes) {
        test::RamDisk disk;
        install(disk);
        disk.writesLeft = writes;
        heal(disk, false);
        disk.writesLeft = -1;
        auto checker = std::make_unique<Checker>(disk, quiet);
        TEST_ASSERT_TRUE(checker->check());
        TEST_ASSERT_FALSE_MESSAGE(checker->report().blocked(), "two entries for one tree");
        heal(disk);
        assertHealthy(disk);
    }
}

void test_a_cut_during_the_restore_is_finished_at_the_next_start() {
    for (int writes = 0; writes < 3; ++writes) {
        test::RamDisk disk;
        install(disk);
        tearLabelSector(disk);
        disk.writesLeft = writes;
        heal(disk, false);
        disk.writesLeft = -1;
        heal(disk);
        assertHealthy(disk);
    }
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_new_volume_moves_openosc_out_of_the_label_sector);
    RUN_TEST(test_the_moved_entry_survives_the_next_torn_label_sector);
    RUN_TEST(test_a_torn_label_sector_brings_openosc_back);
    RUN_TEST(test_two_lost_candidates_are_left_alone);
    RUN_TEST(test_a_blocked_volume_is_left_alone);
    RUN_TEST(test_a_volume_without_openosc_and_nothing_lost_is_a_new_install);
    RUN_TEST(test_a_cut_during_the_move_is_finished_at_the_next_start);
    RUN_TEST(test_a_cut_during_the_restore_is_finished_at_the_next_start);
    return UNITY_END();
}
