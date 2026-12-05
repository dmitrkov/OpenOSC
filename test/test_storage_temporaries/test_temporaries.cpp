// The .TMP files a cut left behind are deleted at start (fork #19); the ones still wanted stay.
#include "ram_disk.hpp"
#include "openosc/storage/temporaries.hpp"
#include <unity.h>

namespace {
void file(const char* path) { TEST_ASSERT_TRUE_MESSAGE(test::writeFile(path, "x", 1), path); }
bool exists(const char* path) { return f_stat(path, nullptr) == FR_OK; }
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

void test_left_temporaries_go_and_wanted_ones_stay() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    for (const char* path : {"/openosc", "/openosc/UPDATE", "/openosc/SETTINGS", "/openosc/SCREENSHOTS",
                             "/openosc/CAPTURES", "/openosc/LOGS", "/openosc/DECODE", "/openosc/FRA", "/openosc/FONTS",
                             "/openosc/BACKUP"})
        TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    const char* const gone[] = {"/openosc/.WEB-UPLOAD.TMP", "/openosc/UPDATE/OpenOSC-Firmware-ZT703S.TMP",
                                "/openosc/SCREENSHOTS/SCR00001.TMP", "/openosc/CAPTURES/CAP00001.TMP",
                                "/openosc/LOGS/OLD00001.TMP", "/openosc/DECODE/DEC00001.TMP",
                                "/openosc/FRA/FRA00001.TMP", "/openosc/FONTS/CJK.TMP"};
    // DMM logs and sessions sync every minute so that a cut keeps them (developer, 2026-12-05).
    const char* const kept[] = {"/openosc/SCREENSHOTS/SCR00002.PNG", "/openosc/LOGS/SES00001.TMP", "/openosc/LOGS/DMM00001.TMP",
                                "/openosc/SETTINGS/settings.json.tmp", "/openosc/UPDATE/theme.json.tmp",
                                "/openosc/BACKUP/FACTORY_BOOT_08000000.tmp"};
    for (const char* path : gone) file(path);
    for (const char* path : kept) file(path);
    TEST_ASSERT_EQUAL(sizeof gone / sizeof *gone, openosc::storage::sweepTemporaries());
    for (const char* path : gone) TEST_ASSERT_FALSE_MESSAGE(exists(path), path);
    for (const char* path : kept) TEST_ASSERT_TRUE_MESSAGE(exists(path), path);
}

unsigned checkpoints = 0;
void checkpoint() { ++checkpoints; }

// A web upload stages its file beside its target, in any folder under /openosc: a cut leaves it there.
void test_a_web_upload_stage_goes_from_any_folder() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    for (const char* path : {"/openosc", "/openosc/MYDIR", "/openosc/BACKUP"}) TEST_ASSERT_EQUAL(FR_OK, f_mkdir(path));
    file("/openosc/MYDIR/.WEB-UPLOAD.TMP");
    file("/openosc/MYDIR/NOTES.TMP"); // Not a writer's folder: the user's own file stays.
    file("/openosc/BACKUP/.WEB-UPLOAD.TMP");
    checkpoints = 0;
    TEST_ASSERT_EQUAL(2, openosc::storage::sweepTemporaries(checkpoint));
    TEST_ASSERT_FALSE(exists("/openosc/MYDIR/.WEB-UPLOAD.TMP"));
    TEST_ASSERT_FALSE(exists("/openosc/BACKUP/.WEB-UPLOAD.TMP"));
    TEST_ASSERT_TRUE(exists("/openosc/MYDIR/NOTES.TMP"));
    TEST_ASSERT_TRUE(checkpoints >= 3); // The watchdog kept up with every entry looked at.
}

void test_missing_folders_are_no_error() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(0, openosc::storage::sweepTemporaries());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_left_temporaries_go_and_wanted_ones_stay);
    RUN_TEST(test_a_web_upload_stage_goes_from_any_folder);
    RUN_TEST(test_missing_folders_are_no_error);
    return UNITY_END();
}
