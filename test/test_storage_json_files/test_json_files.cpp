// Settings still save on a full volume (fork #19): the previous copy makes room for the new one.
#include "ram_disk.hpp"
#include "openosc/storage/json_files.hpp"
#include <string>
#include <unity.h>

using openosc::JsonFiles;

namespace {
constexpr const char* Path = "/openosc/SETTINGS/settings.json";
constexpr const char* Previous = "/openosc/SETTINGS/settings.previous.json";

std::string text(const char* path) {
    std::vector<uint8_t> data;
    TEST_ASSERT_TRUE_MESSAGE(test::readFile(path, data), path);
    return std::string(data.begin(), data.end());
}
// Every free cluster taken by one file.
void fill() {
    FIL file;
    TEST_ASSERT_EQUAL(FR_OK, f_open(&file, "/FILL.BIN", FA_CREATE_NEW | FA_WRITE));
    static uint8_t chunk[4096];
    for (UINT written = sizeof chunk; written == sizeof chunk;)
        TEST_ASSERT_EQUAL(FR_OK, f_write(&file, chunk, sizeof chunk, &written));
    TEST_ASSERT_EQUAL(FR_OK, f_close(&file));
    DWORD free = 1;
    FATFS* fs;
    TEST_ASSERT_EQUAL(FR_OK, f_getfree("", &free, &fs));
    TEST_ASSERT_EQUAL(0, free);
}
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

void test_a_full_volume_still_takes_new_settings() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    for (const char* path : {"/openosc", "/openosc/SETTINGS"}) TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"a\":1}", 7));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"b\":2}", 7));
    fill();
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"c\":3}", 7));
    TEST_ASSERT_EQUAL_STRING("{\"c\":3}", text(Path).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"b\":2}", text(Previous).c_str());
}

// No room even then: the file stays as it was, and no empty .tmp is left in its folder.
void test_no_room_at_all_keeps_the_file_and_leaves_no_temporary() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    for (const char* path : {"/openosc", "/openosc/SETTINGS"}) TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"a\":1}", 7));
    fill();
    TEST_ASSERT_FALSE(JsonFiles::write(Path, "{\"b\":2}", 7));
    TEST_ASSERT_EQUAL_STRING("{\"a\":1}", text(Path).c_str());
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat("/openosc/SETTINGS/settings.json.tmp", nullptr));
}

// The previous copy is deleted only when that makes room: else it stays for a later restore.
void test_a_previous_copy_too_small_to_make_room_stays() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    for (const char* path : {"/openosc", "/openosc/SETTINGS"}) TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"a\":1}", 7));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"b\":2}", 7));
    fill();
    const std::string big(5000, ' '); // Two clusters of 4 KiB; the previous copy frees one.
    TEST_ASSERT_FALSE(JsonFiles::write(Path, big.c_str(), big.size()));
    TEST_ASSERT_EQUAL_STRING("{\"b\":2}", text(Path).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"a\":1}", text(Previous).c_str());
}

namespace {
constexpr const char* Temporary = "/openosc/SETTINGS/settings.json.tmp";
uint32_t fatWrites(const test::RamDisk& disk) { return disk.writes[test::fatfs.fatbase]; }
void twoSaves(test::RamDisk& disk) {
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    for (const char* path : {"/openosc", "/openosc/SETTINGS"}) TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"a\":1}", 7));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"b\":2}", 7));
}
} // namespace

// NOR wear (fork #26): a save with a previous copy rewrites that copy's cluster instead of taking a new
// one: no FAT write (was 2), four directory writes (was 5) and the data.
void test_a_repeated_save_writes_no_fat_and_four_directory_blocks() {
    test::RamDisk disk;
    twoSaves(disk);
    const uint32_t fat = fatWrites(disk), all = disk.written();
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"c\":3}", 7));
    TEST_ASSERT_EQUAL(0, fatWrites(disk) - fat);
    TEST_ASSERT_LESS_OR_EQUAL(5, disk.written() - all);
    TEST_ASSERT_EQUAL_STRING("{\"c\":3}", text(Path).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"b\":2}", text(Previous).c_str());
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat(Temporary, nullptr));
}

// A cut at any write of such a save: the settings are the old or the new ones, as JsonProfile::load
// finds them (the file; with it gone, its verified .tmp, fork #18).
void test_a_cut_during_a_repeated_save_leaves_the_old_or_the_new_settings() {
    for (int cut = 0; cut < 8; ++cut) {
        test::RamDisk disk;
        twoSaves(disk);
        disk.writesLeft = cut;
        JsonFiles::write(Path, "{\"c\":3}", 7);
        test::RamDisk after;
        after.bytes = disk.bytes;
        test::unmount();
        TEST_ASSERT_TRUE(test::mount(after));
        std::vector<uint8_t> data;
        const bool current = test::readFile(Path, data);
        if (!current) TEST_ASSERT_TRUE_MESSAGE(test::readFile(Temporary, data), "no settings left");
        const std::string found(data.begin(), data.end());
        TEST_ASSERT_TRUE_MESSAGE(found == "{\"c\":3}" || (current && found == "{\"b\":2}"), found.c_str());
        test::unmount();
    }
}

// BootGuard's states (fork #26): the same size rewritten in place, one data and one directory write.
void test_overwrite_replaces_a_same_size_file_in_place() {
    test::RamDisk disk;
    twoSaves(disk);
    const uint32_t fat = fatWrites(disk), all = disk.written();
    TEST_ASSERT_TRUE(JsonFiles::overwrite(Path, "{\"z\":9}", 7));
    TEST_ASSERT_EQUAL(0, fatWrites(disk) - fat);
    TEST_ASSERT_LESS_OR_EQUAL(2, disk.written() - all);
    TEST_ASSERT_EQUAL_STRING("{\"z\":9}", text(Path).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"a\":1}", text(Previous).c_str()); // Not renamed.
}

void test_overwrite_refuses_another_size_or_a_missing_file() {
    test::RamDisk disk;
    twoSaves(disk);
    TEST_ASSERT_FALSE(JsonFiles::overwrite(Path, "{\"z\":10}", 8));
    TEST_ASSERT_EQUAL_STRING("{\"b\":2}", text(Path).c_str());
    TEST_ASSERT_FALSE(JsonFiles::overwrite("/openosc/SETTINGS/none.json", "{\"z\":9}", 7));
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat("/openosc/SETTINGS/none.json", nullptr));
}

// A cut during it: the file holds the old bytes or the new ones (one block each on the device).
void test_a_cut_during_overwrite_leaves_the_old_or_the_new_bytes() {
    for (int cut = 0; cut < 3; ++cut) {
        test::RamDisk disk;
        twoSaves(disk);
        disk.writesLeft = cut;
        JsonFiles::overwrite(Path, "{\"z\":9}", 7);
        test::RamDisk after;
        after.bytes = disk.bytes;
        test::unmount();
        TEST_ASSERT_TRUE(test::mount(after));
        const std::string found = text(Path);
        TEST_ASSERT_TRUE_MESSAGE(found == "{\"z\":9}" || found == "{\"b\":2}", found.c_str());
        test::unmount();
    }
}

// The previous copy's clusters too few for the new text: a new .tmp, as before (restage would grow it).
void test_a_text_longer_than_the_previous_copy_s_clusters_takes_a_new_copy() {
    test::RamDisk disk;
    twoSaves(disk);
    const std::string big(5000, 'x'); // Two clusters; the previous copy has one.
    TEST_ASSERT_TRUE(JsonFiles::write(Path, big.c_str(), big.size()));
    TEST_ASSERT_TRUE(text(Path) == big);
    TEST_ASSERT_EQUAL_STRING("{\"b\":2}", text(Previous).c_str());
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat(Temporary, nullptr));
}

// More clusters than the new text needs: rewritten in place, the rest freed.
void test_a_text_shorter_than_the_previous_copy_s_clusters_is_rewritten_in_it() {
    test::RamDisk disk;
    twoSaves(disk);
    const std::string big(5000, 'y'), bigger(6000, 'z');
    TEST_ASSERT_TRUE(JsonFiles::write(Path, big.c_str(), big.size()));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, bigger.c_str(), bigger.size())); // Previous: two clusters.
    DWORD before = 0, after = 0;
    FATFS* fs;
    TEST_ASSERT_EQUAL(FR_OK, f_getfree("", &before, &fs));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"c\":3}", 7));
    TEST_ASSERT_EQUAL(FR_OK, f_getfree("", &after, &fs));
    TEST_ASSERT_EQUAL_STRING("{\"c\":3}", text(Path).c_str());
    TEST_ASSERT_TRUE(text(Previous) == bigger);
    TEST_ASSERT_EQUAL(before + 1, after); // The rewritten copy's second cluster freed, none lost.
}

// A .tmp left beside a valid file (a cut before its rename): not the newest copy, replaced.
void test_a_stale_temporary_beside_the_file_is_replaced() {
    test::RamDisk disk;
    twoSaves(disk);
    TEST_ASSERT_TRUE(test::writeFile(Temporary, "{\"old\":0}", 9));
    TEST_ASSERT_TRUE(JsonFiles::write(Path, "{\"c\":3}", 7));
    TEST_ASSERT_EQUAL_STRING("{\"c\":3}", text(Path).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"b\":2}", text(Previous).c_str());
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat(Temporary, nullptr));
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_text_longer_than_the_previous_copy_s_clusters_takes_a_new_copy);
    RUN_TEST(test_a_text_shorter_than_the_previous_copy_s_clusters_is_rewritten_in_it);
    RUN_TEST(test_a_stale_temporary_beside_the_file_is_replaced);
    RUN_TEST(test_a_full_volume_still_takes_new_settings);
    RUN_TEST(test_no_room_at_all_keeps_the_file_and_leaves_no_temporary);
    RUN_TEST(test_a_previous_copy_too_small_to_make_room_stays);
    RUN_TEST(test_a_repeated_save_writes_no_fat_and_four_directory_blocks);
    RUN_TEST(test_a_cut_during_a_repeated_save_leaves_the_old_or_the_new_settings);
    RUN_TEST(test_overwrite_replaces_a_same_size_file_in_place);
    RUN_TEST(test_overwrite_refuses_another_size_or_a_missing_file);
    RUN_TEST(test_a_cut_during_overwrite_leaves_the_old_or_the_new_bytes);
    return UNITY_END();
}
