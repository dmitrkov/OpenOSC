// The files the Wireless Module sends (fork #29, developer 2026-12-06): screenshots, DMM sessions and logs,
// the Scope's CSV plain or gzipped; not the raw captures, not a .TMP still being written.
#include "openosc/companion/upload_files.hpp"
#include <cstring>
#include <unity.h>

using namespace openosc::companion;

void setUp() {}
void tearDown() {}

void test_the_files_sent() {
    TEST_ASSERT_TRUE(uploadable("/openosc/SCREENSHOTS/SCR00012-1A2B3C4D.PNG"));
    TEST_ASSERT_TRUE(uploadable("/openosc/LOGS/SES00003.CSV"));
    TEST_ASSERT_TRUE(uploadable("/openosc/LOGS/DMM00004.CSV"));
    TEST_ASSERT_TRUE(uploadable("/openosc/CAPTURES/CAP00005.CSV"));
    TEST_ASSERT_TRUE(uploadable("/openosc/CAPTURES/CAP00006.CSV.GZ"));
    TEST_ASSERT_TRUE(uploadable("/openosc/captures/cap00006.csv.gz")); // FAT names are case-insensitive.
}
void test_the_files_not_sent() {
    TEST_ASSERT_FALSE(uploadable("/openosc/CAPTURES/CAP00007.RAW"));
    TEST_ASSERT_FALSE(uploadable("/openosc/CAPTURES/CAP00007.RAW.GZ"));
    TEST_ASSERT_FALSE(uploadable("/openosc/LOGS/SES00008.TMP"));
    TEST_ASSERT_FALSE(uploadable("/openosc/SCREENSHOTS/SCR00009.TMP"));
    TEST_ASSERT_FALSE(uploadable("/openosc/LOGS/CAP00010.CSV"));       // A capture's name in another folder.
    TEST_ASSERT_FALSE(uploadable("/openosc/DECODE/DEC00001.CSV"));     // Decoded events: not asked for.
    TEST_ASSERT_FALSE(uploadable("/openosc/LOGS/SUB/SES00001.CSV"));   // Not in the folder itself.
    TEST_ASSERT_FALSE(uploadable("/openosc/SCREENSHOTS/NOTES.PNG"));   // No number.
    TEST_ASSERT_FALSE(uploadable("SES00001.CSV"));
    TEST_ASSERT_FALSE(uploadable(""));
    TEST_ASSERT_FALSE(uploadable(nullptr));
}
void test_a_kind_per_folder_and_prefix() {
    TEST_ASSERT_EQUAL(UploadKindCount, sizeof UploadKinds / sizeof *UploadKinds);
    for (unsigned k = 0; k < UploadKindCount; ++k)
        for (unsigned j = k + 1; j < UploadKindCount; ++j)
            TEST_ASSERT_FALSE(!std::strcmp(UploadKinds[k].folder, UploadKinds[j].folder) &&
                              !std::strcmp(UploadKinds[k].prefix, UploadKinds[j].prefix));
    TEST_ASSERT_EQUAL(0, uploadKind("/openosc/SCREENSHOTS", "SCR00001-00000000.PNG"));
    TEST_ASSERT_EQUAL(UploadKindCount, uploadKind("/openosc/CAPTURES", "CAP00001.RAW"));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_files_sent);
    RUN_TEST(test_the_files_not_sent);
    RUN_TEST(test_a_kind_per_folder_and_prefix);
    return UNITY_END();
}
