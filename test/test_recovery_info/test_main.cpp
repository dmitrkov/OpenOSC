// The version a Recovery carries in its image (fork #39) and the install marker, found by one scan of the
// Recovery region's words (RecoveryInfo, src/update/recovery_info.cpp): the record is a marker of four
// words, then the version, NUL-terminated, in 32 bytes. Images before it carry none; a marker whose
// version is not printable text is no record.
#include "openosc/update/recovery_info.hpp"
#include <cstring>
#include <unity.h>

using openosc::RecoveryInfo;

namespace {
constexpr uint32_t Words = 64;
uint32_t region[Words];
constexpr uint32_t VersionWords = RecoveryInfo::VersionBytes / 4;

// The record (as src/main.cpp places it) at word `at` of an erased region.
void record(uint32_t at, const char *version) {
    std::memset(region, 0xff, sizeof region);
    std::memcpy(&region[at], RecoveryInfo::Marker, sizeof RecoveryInfo::Marker);
    char text[RecoveryInfo::VersionBytes] = {};
    std::strncpy(text, version, sizeof text);
    std::memcpy(&region[at + 4], text, sizeof text);
}
} // namespace

void setUp() {}
void tearDown() {}

void test_the_version_after_the_marker_is_read() {
    record(10, "0.23.18-dk.3");
    char version[RecoveryInfo::VersionBytes];
    TEST_ASSERT_TRUE(RecoveryInfo::version(region, Words, version));
    TEST_ASSERT_EQUAL_STRING("0.23.18-dk.3", version);
}

void test_a_region_without_the_record_has_no_version() {
    std::memset(region, 0xff, sizeof region);
    char version[RecoveryInfo::VersionBytes] = "stale";
    TEST_ASSERT_FALSE(RecoveryInfo::version(region, Words, version));
    TEST_ASSERT_EQUAL_STRING("", version);
}

// The record's last word on the region's last word: read; one word further, cut off: none.
void test_a_record_at_the_end_of_the_region() {
    record(Words - 4 - VersionWords, "0.23.18");
    char version[RecoveryInfo::VersionBytes];
    TEST_ASSERT_TRUE(RecoveryInfo::version(region, Words, version));
    TEST_ASSERT_EQUAL_STRING("0.23.18", version);
    TEST_ASSERT_FALSE(RecoveryInfo::version(region, Words - 1, version));
}

// A version that fills the 32 bytes has no terminator: not a record. Nor is one with a control byte.
void test_a_version_without_its_terminator_or_printable_text_is_none() {
    char version[RecoveryInfo::VersionBytes];
    record(0, "0123456789abcdef0123456789abcdef");
    TEST_ASSERT_FALSE(RecoveryInfo::version(region, Words, version));
    record(0, "0.23\x01");
    TEST_ASSERT_FALSE(RecoveryInfo::version(region, Words, version));
    record(0, "");
    TEST_ASSERT_FALSE(RecoveryInfo::version(region, Words, version));
    record(0, "0.23\"3"); // SYST:REC:VERS? quotes it: a quote inside would end the string.
    TEST_ASSERT_FALSE(RecoveryInfo::version(region, Words, version));
}

// The marker's words also where they are not a record (a copy in the image's data): the next one counts.
void test_a_marker_without_a_valid_version_is_passed_over() {
    record(30, "0.23.18-dk.3");
    std::memcpy(&region[2], RecoveryInfo::Marker, sizeof RecoveryInfo::Marker); // Erased words after it.
    char version[RecoveryInfo::VersionBytes];
    TEST_ASSERT_TRUE(RecoveryInfo::version(region, Words, version));
    TEST_ASSERT_EQUAL_STRING("0.23.18-dk.3", version);
}

// The install marker (RecoveryRequest::installSupported) through the same scan.
void test_the_scan_finds_any_marker_from_where_it_starts() {
    std::memset(region, 0, sizeof region);
    const uint32_t marker[4] = {0x5243534f, 0x54534e49, 0x31514552, 0xb7a2a5c4};
    std::memcpy(&region[7], marker, sizeof marker);
    std::memcpy(&region[40], marker, sizeof marker);
    TEST_ASSERT_EQUAL_UINT32(7, RecoveryInfo::find(region, Words, marker));
    TEST_ASSERT_EQUAL_UINT32(40, RecoveryInfo::find(region, Words, marker, 8));
    TEST_ASSERT_EQUAL_UINT32(Words, RecoveryInfo::find(region, Words, marker, 41));
    TEST_ASSERT_EQUAL_UINT32(10, RecoveryInfo::find(region, 10, marker, 8)); // Count: none.
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_the_version_after_the_marker_is_read);
    RUN_TEST(test_a_region_without_the_record_has_no_version);
    RUN_TEST(test_a_record_at_the_end_of_the_region);
    RUN_TEST(test_a_version_without_its_terminator_or_printable_text_is_none);
    RUN_TEST(test_a_marker_without_a_valid_version_is_passed_over);
    RUN_TEST(test_the_scan_finds_any_marker_from_where_it_starts);
    return UNITY_END();
}
