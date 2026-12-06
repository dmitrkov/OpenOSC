// The sequence numbers of the files the instrument writes (fork #29): "<prefix><5 digits>" then '.' or
// '-' (a screenshot's pixel CRC). A new file takes the highest number in its folder plus one, over every
// extension and the .TMP of a write in progress, so a number never comes back after a delete and the
// Wireless Module can send "everything after the last one sent".
#include "ram_disk.hpp"
#include "openosc/storage/numbered_files.hpp"
#include <unity.h>

using openosc::storage::fileNumber;
using openosc::storage::highestFileNumber;

namespace {
void file(const char* path) { TEST_ASSERT_TRUE_MESSAGE(test::writeFile(path, "x", 1), path); }
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

void test_a_name_gives_its_number() {
    TEST_ASSERT_EQUAL(7, fileNumber("CAP00007.CSV", "CAP"));
    TEST_ASSERT_EQUAL(7, fileNumber("CAP00007.CSV.GZ", "CAP"));
    TEST_ASSERT_EQUAL(12, fileNumber("DMM00012.TMP", "DMM"));
    TEST_ASSERT_EQUAL(99999, fileNumber("SES99999.CSV", "SES"));
    TEST_ASSERT_EQUAL(42, fileNumber("SCR00042-1A2B3C4D.PNG", "SCR"));
    TEST_ASSERT_EQUAL(3, fileNumber("cap00003.csv", "CAP")); // FAT names are case-insensitive.
}
void test_other_names_give_none() {
    TEST_ASSERT_EQUAL(0, fileNumber("SES00007.CSV", "CAP"));  // Another prefix.
    TEST_ASSERT_EQUAL(0, fileNumber("CAP0007.CSV", "CAP"));   // Four digits.
    TEST_ASSERT_EQUAL(0, fileNumber("CAP000071.CSV", "CAP")); // Six digits.
    TEST_ASSERT_EQUAL(0, fileNumber("CAP00007", "CAP"));      // No extension.
    TEST_ASSERT_EQUAL(0, fileNumber("CAP0000x.CSV", "CAP"));
    TEST_ASSERT_EQUAL(0, fileNumber("CAP", "CAP"));
    TEST_ASSERT_EQUAL(0, fileNumber("", "CAP"));
}
void test_the_highest_number_counts_every_extension_and_temporaries() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/openosc"));
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/openosc/CAPTURES"));
    uint32_t highest = 123;
    TEST_ASSERT_TRUE(highestFileNumber("/openosc/CAPTURES", "CAP", highest));
    TEST_ASSERT_EQUAL(0, highest); // An empty folder.
    file("/openosc/CAPTURES/CAP00003.CSV");
    file("/openosc/CAPTURES/CAP00007.RAW.GZ");
    file("/openosc/CAPTURES/CAP00009.TMP");
    file("/openosc/CAPTURES/XYZ00050.CSV");
    TEST_ASSERT_EQUAL(FR_OK, f_mkdir("/openosc/CAPTURES/CAP00080")); // A folder is not a file.
    TEST_ASSERT_TRUE(highestFileNumber("/openosc/CAPTURES", "CAP", highest));
    TEST_ASSERT_EQUAL(9, highest);
    TEST_ASSERT_FALSE(highestFileNumber("/openosc/MISSING", "CAP", highest));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_a_name_gives_its_number);
    RUN_TEST(test_other_names_give_none);
    RUN_TEST(test_the_highest_number_counts_every_extension_and_temporaries);
    return UNITY_END();
}
