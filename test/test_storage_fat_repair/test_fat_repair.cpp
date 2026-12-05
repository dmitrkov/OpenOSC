// FAT CHECK -> REPAIR keeps unlinked data: a lost directory tree comes back (as /openosc when that is the
// one lost, else as FOUND.nnn), a lost file chain as FILEnnnn.CHK, nothing with data is freed. The torn
// root of 2026-12-05 (fork issue #15/#16): the factory boot rewrote the first 4 KiB root sector, a power
// cut left it erased (0xFF), and /openosc's entry went with it while its tree from cluster 2 stayed whole.
#include "ram_disk.hpp"
#include "openosc/storage/fat/checker.hpp"
#include <memory>
#include <string>
#include <unity.h>

using openosc::fat::Checker;
using openosc::fat::Volume;

namespace {
struct Quiet : openosc::fat::Observer {
    void progress(const char*, uint32_t, uint32_t) override {}
} quiet;

const char Settings[] = "{\"display\":{\"language\":\"uk\"}}";
const char* const Stock[] = {"FIRMWARE", "APPLICATION", "LOG", "PIC", "DATA"}; // The factory boot's folders.

std::vector<uint8_t> pattern(size_t size, uint8_t seed) {
    std::vector<uint8_t> data(size);
    for (size_t i = 0; i < size; ++i) data[i] = uint8_t(i * 7 + seed);
    return data;
}
void stockFolders() {
    for (const char* name : Stock) {
        const FRESULT result = f_mkdir(name);
        TEST_ASSERT_TRUE(result == FR_OK || result == FR_EXIST);
    }
}
// The disk after a factory boot and an OpenOSC start: label, stock folders, the /openosc tree.
void install(test::RamDisk& disk) {
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    stockFolders();
    for (const char* path : {"/openosc", "/openosc/UPDATE", "/openosc/SETTINGS", "/openosc/UI", "/openosc/CALIBRATION",
                             "/openosc/SETCOPY", "/openosc/SCREENSHOTS"})
        TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    TEST_ASSERT_TRUE(test::writeFile("/openosc/SETTINGS/settings.json", Settings, sizeof Settings - 1));
    const auto shot = pattern(20000, 1); // Five 4 KiB clusters.
    TEST_ASSERT_TRUE(test::writeFile("/openosc/SCREENSHOTS/SCR00001.PNG", shot.data(), UINT(shot.size())));
    TEST_ASSERT_TRUE(test::unmount());
}
uint32_t rootSector(test::RamDisk& disk) {
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    return volume.geometry().rootSector;
}
// The cut between the factory boot's erase and program of the label's root sector, then its next start:
// the label and the stock folders made again where FatFs finds free entries (after the erased ones).
void tearRoot(test::RamDisk& disk) {
    std::memset(disk.sector(rootSector(disk)), 0xff, test::RamDisk::SectorBytes);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_setlabel("FLASH"));
    stockFolders();
    TEST_ASSERT_TRUE(test::unmount());
}
// The root entry named `name` (8.3, space padded) lost: its first byte set to the deleted mark.
void unlink(test::RamDisk& disk, const char (&name)[12]) {
    uint8_t* root = disk.sector(rootSector(disk));
    for (unsigned i = 0; i < 512; ++i) {
        if (!std::memcmp(root + i * 32, name, 11)) { root[i * 32] = 0xe5; return; }
    }
    TEST_FAIL_MESSAGE("root entry not found");
}
std::unique_ptr<Checker> checked(test::RamDisk& disk) {
    auto checker = std::make_unique<Checker>(disk, quiet);
    TEST_ASSERT_TRUE_MESSAGE(checker->check(), checker->error() ? checker->error() : "check failed");
    return checker;
}
bool repaired(test::RamDisk& disk) {
    auto checker = checked(disk);
    const bool ok = checker->repair(checker->report().fingerprint);
    if (!ok) TEST_MESSAGE(checker->error() ? checker->error() : "repair failed");
    return ok;
}
void assertFile(const char* path, const void* expected, size_t size) {
    std::vector<uint8_t> data;
    TEST_ASSERT_TRUE_MESSAGE(test::readFile(path, data), path);
    TEST_ASSERT_EQUAL(size, data.size());
    TEST_ASSERT_EQUAL_MEMORY(expected, data.data(), size);
}
void assertClean(test::RamDisk& disk) {
    const auto r = checked(disk)->report();
    TEST_ASSERT_FALSE(r.blocked());
    TEST_ASSERT_EQUAL(0, r.lostClusters);
    TEST_ASSERT_EQUAL(0, r.fixes());
}
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

void test_a_torn_root_reports_the_lost_openosc_tree() {
    test::RamDisk disk;
    install(disk);
    tearRoot(disk);
    const auto r = checked(disk)->report();
    TEST_ASSERT_FALSE(r.blocked());
    TEST_ASSERT_EQUAL(128, r.erasedEntries); // The whole 4 KiB root sector: 128 entries of 32 bytes.
    TEST_ASSERT_TRUE(r.lostClusters > 0);
    TEST_ASSERT_EQUAL(1, r.lostDirectories); // /openosc; the old stock folders were empty.
    TEST_ASSERT_EQUAL(0, r.lostFiles);
    TEST_ASSERT_TRUE(r.restoresOpenosc);
}

void test_repair_brings_back_openosc_with_its_files() {
    test::RamDisk disk;
    install(disk);
    tearRoot(disk);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    assertFile("/openosc/SETTINGS/settings.json", Settings, sizeof Settings - 1);
    const auto shot = pattern(20000, 1);
    assertFile("/openosc/SCREENSHOTS/SCR00001.PNG", shot.data(), shot.size());
    DIR dir;
    TEST_ASSERT_EQUAL(FR_OK, f_opendir(&dir, "/openosc/UPDATE"));
    f_closedir(&dir);
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat("/FOUND.000", nullptr)); // Empty stock folders hold nothing to keep.
    TEST_ASSERT_TRUE(test::unmount());
    assertClean(disk);
}

void test_a_lost_folder_beside_openosc_comes_back_as_found() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/KEEP"));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/KEEP/INNER"));
    TEST_ASSERT_TRUE(test::writeFile("/KEEP/INNER/A.TXT", "hello", 5));
    TEST_ASSERT_TRUE(test::unmount());
    unlink(disk, "KEEP       ");
    const auto r = checked(disk)->report();
    TEST_ASSERT_EQUAL(1, r.lostDirectories); // KEEP; INNER and A.TXT come back inside it.
    TEST_ASSERT_EQUAL(0, r.lostFiles);
    TEST_ASSERT_FALSE(r.restoresOpenosc);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    assertFile("/FOUND.000/INNER/A.TXT", "hello", 5);
    TEST_ASSERT_TRUE(test::unmount());
    assertClean(disk);
}

void test_a_lost_file_chain_comes_back_as_chk() {
    test::RamDisk disk;
    install(disk);
    const auto data = pattern(3 * 4096 + 100, 9); // Four clusters, the last one partly used.
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/BIG.BIN", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    unlink(disk, "BIG     BIN");
    const auto r = checked(disk)->report();
    TEST_ASSERT_EQUAL(0, r.lostDirectories);
    TEST_ASSERT_EQUAL(1, r.lostFiles);
    TEST_ASSERT_EQUAL(4, r.lostClusters);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    std::vector<uint8_t> found;
    TEST_ASSERT_TRUE(test::readFile("/FILE0000.CHK", found));
    TEST_ASSERT_EQUAL(4 * 4096, found.size()); // The whole chain: the true length went with the entry.
    TEST_ASSERT_EQUAL_MEMORY(data.data(), found.data(), data.size());
    TEST_ASSERT_TRUE(test::unmount());
    assertClean(disk);
}

void test_a_lost_empty_folder_is_freed() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/EMPTY"));
    TEST_ASSERT_TRUE(test::unmount());
    unlink(disk, "EMPTY      ");
    const auto before = checked(disk)->report();
    TEST_ASSERT_EQUAL(1, before.lostClusters);
    TEST_ASSERT_EQUAL(0, before.lostDirectories);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat("/FOUND.000", nullptr));
    TEST_ASSERT_TRUE(test::unmount());
    const auto after = checked(disk)->report();
    TEST_ASSERT_EQUAL(before.freeClusters + 1, after.freeClusters);
    assertClean(disk);
}

// The journal keeps the boot sector as the stock loader mounts it (block_journal.cpp writeBoot): a label
// that differs only in the BPB (Windows renamed the volume) is not a fix the repair can make.
void test_a_boot_locked_volume_keeps_its_bpb_label() {
    test::RamDisk disk;
    install(disk);
    std::memcpy(disk.sector(0) + 43, "OTHER      ", 11);
    const auto data = pattern(5000, 3);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/LOST.BIN", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    unlink(disk, "LOST    BIN");
    disk.locked = true;
    TEST_ASSERT_FALSE(checked(disk)->report().label);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_EQUAL_MEMORY("OTHER      ", disk.sector(0) + 43, 11);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_stat("/FILE0000.CHK", nullptr));
    TEST_ASSERT_TRUE(test::unmount());
}

void test_a_full_root_refuses_before_writing() {
    test::RamDisk disk;
    install(disk);
    const auto data = pattern(5000, 5);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/LOST.BIN", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    unlink(disk, "LOST    BIN");
    TEST_ASSERT_TRUE(test::mount(disk));
    for (unsigned n = 0;; ++n) { // Empty files take root entries and no clusters.
        char name[16];
        std::snprintf(name, sizeof name, "/F%04u", n);
        FIL file;
        if (f_open(&file, name, FA_CREATE_NEW | FA_WRITE) != FR_OK) break;
        f_close(&file);
    }
    TEST_ASSERT_TRUE(test::unmount());
    const std::vector<uint8_t> image = disk.bytes;
    auto checker = checked(disk);
    TEST_ASSERT_EQUAL(1, checker->report().lostFiles);
    TEST_ASSERT_FALSE(checker->repair(checker->report().fingerprint));
    TEST_ASSERT_EQUAL_STRING("ROOT DIRECTORY FULL. REPAIR ON PC.", checker->error());
    TEST_ASSERT_TRUE(image == disk.bytes);
}

// FatFs never joins two chains; a lost cluster whose FAT entry leads into a live file is damage to the FAT
// itself. Linking it back would cross-link that file, freeing it would guess: a PC repair decides.
void test_a_lost_chain_running_into_a_live_file_is_ambiguous() {
    test::RamDisk disk;
    install(disk);
    const auto data = pattern(3 * 4096, 4);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/LIVE.BIN", data.data(), UINT(data.size())));
    FILINFO info;
    TEST_ASSERT_EQUAL(FR_OK, f_stat("/LIVE.BIN", &info));
    TEST_ASSERT_TRUE(test::unmount());
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    uint32_t live = 0, spare = 0;
    for (uint32_t c = 2; c < volume.geometry().clusters + 2 && !spare; ++c) {
        uint32_t value;
        TEST_ASSERT_TRUE(volume.entry(c, value));
        if (!value) spare = c;
    }
    uint8_t* root = disk.sector(volume.geometry().rootSector);
    for (unsigned i = 0; i < 128 && !live; ++i)
        if (!std::memcmp(root + i * 32, "LIVE    BIN", 11)) live = Volume::u16(root + i * 32 + 26);
    TEST_ASSERT_TRUE(live && spare);
    uint32_t second;
    TEST_ASSERT_TRUE(volume.entry(live, second));
    TEST_ASSERT_TRUE(volume.setEntry(0, spare, second) && volume.finish()); // spare -> LIVE.BIN's 2nd cluster.
    const auto r = checked(disk)->report();
    TEST_ASSERT_EQUAL(1, r.lostClusters);
    TEST_ASSERT_TRUE(r.blocked());
}

// A write the disk refuses reports the disk's reason (the journal's), not a failed verify.
void test_a_refused_write_reports_the_disk_reason() {
    test::RamDisk disk;
    install(disk);
    disk.locked = true;
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    uint8_t boot[test::RamDisk::SectorBytes];
    std::memcpy(boot, disk.sector(0), sizeof boot);
    std::memcpy(boot + 43, "OTHER      ", 11);
    TEST_ASSERT_FALSE(volume.write(0, boot));
    TEST_ASSERT_EQUAL_STRING("FORMAT PROTECTED FAT IN RECOVERY", volume.error());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_torn_root_reports_the_lost_openosc_tree);
    RUN_TEST(test_repair_brings_back_openosc_with_its_files);
    RUN_TEST(test_a_lost_folder_beside_openosc_comes_back_as_found);
    RUN_TEST(test_a_lost_file_chain_comes_back_as_chk);
    RUN_TEST(test_a_lost_empty_folder_is_freed);
    RUN_TEST(test_a_boot_locked_volume_keeps_its_bpb_label);
    RUN_TEST(test_a_full_root_refuses_before_writing);
    RUN_TEST(test_a_lost_chain_running_into_a_live_file_is_ambiguous);
    RUN_TEST(test_a_refused_write_reports_the_disk_reason);
    return UNITY_END();
}
