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

namespace {
// FAT edits behind FatFs's back: the damage a torn FAT sector leaves.
struct Fat {
    explicit Fat(test::RamDisk& disk) : volume(disk) { TEST_ASSERT_TRUE(volume.open()); }
    uint32_t get(uint32_t cluster) {
        uint32_t value;
        TEST_ASSERT_TRUE(volume.entry(cluster, value));
        return value;
    }
    void set(uint32_t cluster, uint32_t value) { TEST_ASSERT_TRUE(volume.setEntry(0, cluster, value) && volume.finish()); }
    uint32_t freeCluster(uint32_t after = 2) {
        for (uint32_t c = after; c < volume.geometry().clusters + 2; ++c) if (!get(c)) return c;
        TEST_FAIL_MESSAGE("no free cluster");
        return 0;
    }
    Volume volume;
};
// A lost file of `clusters` clusters: written through FatFs, then its root entry deleted.
uint32_t lostFile(test::RamDisk& disk, const char* path, const char (&name)[12], unsigned clusters) {
    const auto data = pattern(clusters * 4096, 6);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile(path, data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    uint8_t* root = disk.sector(rootSector(disk));
    uint32_t first = 0;
    for (unsigned i = 0; i < 128 && !first; ++i)
        if (!std::memcmp(root + i * 32, name, 11)) first = Volume::u16(root + i * 32 + 26);
    unlink(disk, name);
    return first;
}
// Damage that linking back would turn into cross-links or chain errors: refused before any write.
void assertRefused(test::RamDisk& disk) {
    const std::vector<uint8_t> image = disk.bytes;
    auto checker = checked(disk);
    TEST_ASSERT_TRUE(checker->report().blocked());
    TEST_ASSERT_FALSE(checker->repair(checker->report().fingerprint));
    TEST_ASSERT_TRUE(image == disk.bytes);
}
} // namespace

void test_two_lost_chains_sharing_a_tail_are_ambiguous() {
    test::RamDisk disk;
    install(disk);
    const uint32_t a = lostFile(disk, "/A.BIN", "A       BIN", 2);
    const uint32_t b = lostFile(disk, "/B.BIN", "B       BIN", 2);
    Fat fat(disk);
    fat.set(b, fat.get(a)); // B's first cluster now leads into A's tail.
    assertRefused(disk);
}

void test_a_lost_loop_is_ambiguous() {
    test::RamDisk disk;
    install(disk);
    const uint32_t a = lostFile(disk, "/A.BIN", "A       BIN", 3);
    Fat fat(disk);
    const uint32_t second = fat.get(a), third = fat.get(second);
    fat.set(third, second); // second -> third -> second: no end.
    assertRefused(disk);
}

void test_a_lost_chain_into_a_free_cluster_is_ambiguous() {
    test::RamDisk disk;
    install(disk);
    const uint32_t a = lostFile(disk, "/A.BIN", "A       BIN", 2);
    Fat fat(disk);
    fat.set(fat.get(a), fat.freeCluster(a + 16)); // The last link written, its target's end mark not.
    assertRefused(disk);
}

void test_a_lost_folder_naming_a_live_file_is_ambiguous() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/KEEP"));
    TEST_ASSERT_TRUE(test::writeFile("/KEEP/A.TXT", "hello", 5));
    TEST_ASSERT_TRUE(test::unmount());
    // KEEP/A.TXT made to point at /openosc/SETTINGS/settings.json's cluster, then KEEP lost.
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    const auto& g = volume.geometry();
    uint8_t* root = disk.sector(g.rootSector);
    uint32_t keep = 0;
    for (unsigned i = 0; i < 128 && !keep; ++i)
        if (!std::memcmp(root + i * 32, "KEEP       ", 11)) keep = Volume::u16(root + i * 32 + 26);
    TEST_ASSERT_TRUE(test::mount(disk));
    FILINFO info;
    TEST_ASSERT_EQUAL(FR_OK, f_stat("/openosc/SETTINGS/settings.json", &info));
    FIL file;
    TEST_ASSERT_EQUAL(FR_OK, f_open(&file, "/openosc/SETTINGS/settings.json", FA_READ));
    const uint32_t live = file.obj.sclust;
    f_close(&file);
    TEST_ASSERT_TRUE(test::unmount());
    uint8_t* keepEntries = disk.sector(g.clusterSector(keep));
    for (unsigned i = 2; i < 128; ++i)
        if (!std::memcmp(keepEntries + i * 32, "A       TXT", 11)) { keepEntries[i * 32 + 26] = uint8_t(live); keepEntries[i * 32 + 27] = uint8_t(live >> 8); }
    unlink(disk, "KEEP       ");
    assertRefused(disk);
}

// A file in the root already named OPENOSC: the lost tree comes back as FOUND.000, no second OPENOSC.
void test_a_root_file_named_openosc_keeps_the_lost_tree_as_found() {
    test::RamDisk disk;
    install(disk);
    tearRoot(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/OPENOSC", "x", 1));
    TEST_ASSERT_TRUE(test::unmount());
    TEST_ASSERT_FALSE(checked(disk)->report().restoresOpenosc);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    assertFile("/FOUND.000/SETTINGS/settings.json", Settings, sizeof Settings - 1);
    assertFile("/OPENOSC", "x", 1);
    TEST_ASSERT_TRUE(test::unmount());
    assertClean(disk);
}

// A reason the disk gave for an earlier write does not explain this one.
void test_a_failed_write_does_not_report_an_older_reason() {
    test::RamDisk disk;
    install(disk);
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    disk.refusal = "OLDER JOURNAL ERROR";
    disk.failing = true;
    uint8_t sector[test::RamDisk::SectorBytes];
    std::memcpy(sector, disk.sector(1), sizeof sector);
    TEST_ASSERT_FALSE(volume.write(1, sector));
    TEST_ASSERT_EQUAL_STRING("FAT WRITE FAILED", volume.error());
}

namespace {
// The root filled with empty files (entries, no clusters) until FatFs finds no free entry; then `spare`
// of them deleted again.
void fillRoot(test::RamDisk& disk, unsigned spare) {
    TEST_ASSERT_TRUE(test::mount(disk));
    unsigned n = 0;
    for (;; ++n) {
        char name[16];
        std::snprintf(name, sizeof name, "/F%04u", n);
        FIL file;
        if (f_open(&file, name, FA_CREATE_NEW | FA_WRITE) != FR_OK) break;
        f_close(&file);
    }
    for (unsigned i = 0; i < spare; ++i) {
        char name[16];
        std::snprintf(name, sizeof name, "/F%04u", n - 1 - i);
        TEST_ASSERT_EQUAL(FR_OK, f_unlink(name));
    }
    TEST_ASSERT_TRUE(test::unmount());
}
uint8_t* rootEntry(test::RamDisk& disk, const char (&name)[12]) {
    uint8_t* root = disk.sector(rootSector(disk));
    for (unsigned i = 0; i < 128; ++i) if (!std::memcmp(root + i * 32, name, 11)) return root + i * 32;
    TEST_FAIL_MESSAGE("root entry not found");
    return nullptr;
}
} // namespace

void test_exactly_enough_free_root_entries_is_enough() {
    test::RamDisk disk;
    install(disk);
    lostFile(disk, "/A.BIN", "A       BIN", 1);
    lostFile(disk, "/B.BIN", "B       BIN", 1);
    fillRoot(disk, 2);
    TEST_ASSERT_EQUAL(2, checked(disk)->report().lostFiles);
    TEST_ASSERT_TRUE(repaired(disk));
    assertClean(disk);
}

void test_one_free_root_entry_short_refuses_even_with_other_fixes() {
    test::RamDisk disk;
    install(disk);
    lostFile(disk, "/A.BIN", "A       BIN", 1);
    lostFile(disk, "/B.BIN", "B       BIN", 1);
    fillRoot(disk, 1);
    Volume::put32(rootEntry(disk, "OPENOSC    ") + 28, 4096); // A folder size: a fix repair also makes.
    TEST_ASSERT_EQUAL(1, checked(disk)->report().directorySizes);
    const std::vector<uint8_t> image = disk.bytes;
    auto checker = checked(disk);
    TEST_ASSERT_FALSE(checker->repair(checker->report().fingerprint));
    TEST_ASSERT_EQUAL_STRING("ROOT DIRECTORY FULL. REPAIR ON PC.", checker->error());
    TEST_ASSERT_TRUE(image == disk.bytes);
}

void test_two_lost_folders_come_back_under_two_names() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/ONE"));
    TEST_ASSERT_TRUE(test::writeFile("/ONE/A.TXT", "one", 3));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/TWO"));
    TEST_ASSERT_TRUE(test::writeFile("/TWO/A.TXT", "two", 3));
    TEST_ASSERT_TRUE(test::unmount());
    unlink(disk, "ONE        ");
    unlink(disk, "TWO        ");
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    std::vector<uint8_t> first, second;
    TEST_ASSERT_TRUE(test::readFile("/FOUND.000/A.TXT", first));
    TEST_ASSERT_TRUE(test::readFile("/FOUND.001/A.TXT", second));
    TEST_ASSERT_TRUE(std::string(first.begin(), first.end()) + std::string(second.begin(), second.end()) == "onetwo"
                     || std::string(first.begin(), first.end()) + std::string(second.begin(), second.end()) == "twoone");
    TEST_ASSERT_TRUE(test::unmount());
    assertClean(disk);
}

// A copy of the tree lost beside a live /openosc: it is not the missing /openosc, so FOUND.000.
void test_a_lost_openosc_like_folder_beside_a_live_one_is_found() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    for (const char* path : {"/OLD", "/OLD/SETTINGS", "/OLD/UPDATE"}) TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    TEST_ASSERT_TRUE(test::unmount());
    unlink(disk, "OLD        ");
    TEST_ASSERT_FALSE(checked(disk)->report().restoresOpenosc);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    DIR dir;
    TEST_ASSERT_EQUAL(FR_OK, f_opendir(&dir, "/FOUND.000/SETTINGS"));
    f_closedir(&dir);
    assertFile("/openosc/SETTINGS/settings.json", Settings, sizeof Settings - 1);
    TEST_ASSERT_TRUE(test::unmount());
    assertClean(disk);
}

// A torn entry inside the lost folder: the directory fixes run after the link, over the folder too.
void test_an_erased_entry_inside_a_lost_folder_is_fixed_with_it() {
    test::RamDisk disk;
    install(disk);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/KEEP"));
    TEST_ASSERT_TRUE(test::writeFile("/KEEP/A.TXT", "hello", 5));
    TEST_ASSERT_TRUE(test::writeFile("/KEEP/B.TXT", "torn", 4));
    TEST_ASSERT_TRUE(test::unmount());
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    uint8_t* entries = disk.sector(volume.geometry().clusterSector(Volume::u16(rootEntry(disk, "KEEP       ") + 26)));
    for (unsigned i = 2; i < 128; ++i)
        if (!std::memcmp(entries + i * 32, "B       TXT", 11)) std::memset(entries + i * 32, 0xff, 32);
    unlink(disk, "KEEP       ");
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    assertFile("/FOUND.000/A.TXT", "hello", 5);
    TEST_ASSERT_EQUAL(FR_OK, f_stat("/FILE0000.CHK", nullptr)); // B.TXT's data, its entry gone.
    TEST_ASSERT_TRUE(test::unmount());
    assertClean(disk);
}

namespace {
// A cut between FatFs's writes and the next f_sync: the chain grew, the entry kept an older size.
void shrinkSize(test::RamDisk& disk, const char (&name)[12], uint32_t size) {
    Volume::put32(rootEntry(disk, name) + 28, size);
}
uint32_t freeClusters(test::RamDisk& disk) { return checked(disk)->report().freeClusters; }
} // namespace

// fork #19: a DMM session cut between its syncs ends at its last sync. Past the size the chain may hold
// what a freed cluster held before (no end the reader could find), so a .TMP is cut like any file.
void test_a_temporary_file_longer_than_its_size_ends_at_its_last_sync() {
    test::RamDisk disk;
    install(disk);
    const auto data = pattern(3 * 4096, 7);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/SES00001.TMP", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    shrinkSize(disk, "SES00001TMP", 5000);
    const auto r = checked(disk)->report();
    TEST_ASSERT_FALSE(r.blocked());
    TEST_ASSERT_EQUAL(1, r.longChains);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    assertFile("/SES00001.TMP", data.data(), 5000);
    TEST_ASSERT_TRUE(test::unmount());
    assertClean(disk);
}

// Any other file: what lies past its size was never committed; the chain is cut there.
void test_a_file_longer_than_its_size_is_cut_to_it() {
    test::RamDisk disk;
    install(disk);
    const auto data = pattern(3 * 4096, 8);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/A.BIN", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    shrinkSize(disk, "A       BIN", 100);
    const uint32_t before = freeClusters(disk);
    TEST_ASSERT_FALSE(checked(disk)->report().blocked());
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    assertFile("/A.BIN", data.data(), 100);
    TEST_ASSERT_TRUE(test::unmount());
    TEST_ASSERT_EQUAL(before + 2, freeClusters(disk));
    assertClean(disk);
}

// Size 0 with a chain: an empty file keeps no cluster.
void test_an_empty_size_with_a_chain() {
    test::RamDisk disk;
    install(disk);
    const auto data = pattern(2 * 4096, 9);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/B.BIN", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    shrinkSize(disk, "B       BIN", 0);
    const uint32_t before = freeClusters(disk);
    TEST_ASSERT_TRUE(repaired(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    FILINFO info;
    TEST_ASSERT_EQUAL(FR_OK, f_stat("/B.BIN", &info));
    TEST_ASSERT_EQUAL(0, info.fsize);
    TEST_ASSERT_TRUE(test::unmount());
    TEST_ASSERT_EQUAL(before + 2, freeClusters(disk));
    assertClean(disk);
}

namespace {
// A volume of the older format: two FAT copies (BlockDevice::formatFatCopies without the journal).
bool formatTwoCopies(test::RamDisk& disk) {
    test::mounted = &disk;
    alignas(4) static uint8_t workspace[4096];
    const MKFS_PARM parameters = {FM_FAT | FM_FAT32 | FM_SFD | FM_ALIGN_METADATA, 2, 1, 512, 4096};
    return f_mkfs("", &parameters, workspace, sizeof workspace) == FR_OK && f_mount(&test::fatfs, "", 1) == FR_OK
        && f_setlabel("FLASH") == FR_OK && f_unmount("") == FR_OK;
}
} // namespace

// A cut while FatFs rewrote the second FAT copy: the copies differ, but the active one is whole. The
// volume is blocked for repair, yet safe to write as FatFs reads the active copy (DiskCheck).
void test_a_torn_second_fat_copy_leaves_the_active_one_safe() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(formatTwoCopies(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    const auto data = pattern(3 * 4096, 11);
    TEST_ASSERT_TRUE(test::writeFile("/A.BIN", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    const auto& g = volume.geometry();
    TEST_ASSERT_EQUAL(2, g.copies);
    std::memset(disk.sector(g.fatStart(1 - g.activeFat)) + 2048, 0xff, 2048); // An erased tail.
    const auto r = checked(disk)->report();
    TEST_ASSERT_TRUE(r.blocked());
    TEST_ASSERT_TRUE(r.writable());
}

// The same tear in the active copy: what it lists free may be live. Not writable.
void test_a_torn_active_fat_copy_is_not_writable() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(formatTwoCopies(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    const auto data = pattern(3 * 4096, 12);
    TEST_ASSERT_TRUE(test::writeFile("/A.BIN", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    Volume volume(disk);
    TEST_ASSERT_TRUE(volume.open());
    const auto& g = volume.geometry();
    std::memset(disk.sector(g.fatStart(g.activeFat)), 0xff, 4096); // Every entry of the active copy erased.
    TEST_ASSERT_FALSE(checked(disk)->report().writable());
}

// Shorter than its size: data the entry promises is missing. That stays damage.
void test_a_chain_shorter_than_its_size_is_ambiguous() {
    test::RamDisk disk;
    install(disk);
    const auto data = pattern(4096, 10);
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_TRUE(test::writeFile("/C.BIN", data.data(), UINT(data.size())));
    TEST_ASSERT_TRUE(test::unmount());
    shrinkSize(disk, "C       BIN", 3 * 4096);
    TEST_ASSERT_TRUE(checked(disk)->report().blocked());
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
    RUN_TEST(test_two_lost_chains_sharing_a_tail_are_ambiguous);
    RUN_TEST(test_a_lost_loop_is_ambiguous);
    RUN_TEST(test_a_lost_chain_into_a_free_cluster_is_ambiguous);
    RUN_TEST(test_a_lost_folder_naming_a_live_file_is_ambiguous);
    RUN_TEST(test_a_root_file_named_openosc_keeps_the_lost_tree_as_found);
    RUN_TEST(test_a_failed_write_does_not_report_an_older_reason);
    RUN_TEST(test_exactly_enough_free_root_entries_is_enough);
    RUN_TEST(test_one_free_root_entry_short_refuses_even_with_other_fixes);
    RUN_TEST(test_two_lost_folders_come_back_under_two_names);
    RUN_TEST(test_a_lost_openosc_like_folder_beside_a_live_one_is_found);
    RUN_TEST(test_an_erased_entry_inside_a_lost_folder_is_fixed_with_it);
    RUN_TEST(test_a_temporary_file_longer_than_its_size_ends_at_its_last_sync);
    RUN_TEST(test_a_file_longer_than_its_size_is_cut_to_it);
    RUN_TEST(test_an_empty_size_with_a_chain);
    RUN_TEST(test_a_chain_shorter_than_its_size_is_ambiguous);
    RUN_TEST(test_a_torn_second_fat_copy_leaves_the_active_one_safe);
    RUN_TEST(test_a_torn_active_fat_copy_is_not_writable);
    return UNITY_END();
}
