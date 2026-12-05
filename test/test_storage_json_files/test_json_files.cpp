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

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_a_full_volume_still_takes_new_settings);
    RUN_TEST(test_no_room_at_all_keeps_the_file_and_leaves_no_temporary);
    RUN_TEST(test_a_previous_copy_too_small_to_make_room_stays);
    return UNITY_END();
}
