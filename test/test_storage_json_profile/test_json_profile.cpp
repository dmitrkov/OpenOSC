// A cut between JsonFiles::write's two renames (fork #18): the verified .tmp is the newest copy, the
// file itself gone, the previous one older. The .tmp is taken, not the older copy.
#include "ram_disk.hpp"
#include "openosc/storage/json_profile.hpp"
#include <string>
#include <unity.h>

using openosc::JsonFiles;
using openosc::JsonProfile;

namespace {
constexpr const char* Path = "/openosc/UI/theme.json";
constexpr const char* Previous = "/openosc/UI/theme.previous.json";
constexpr const char* Temporary = "/openosc/UI/theme.json.tmp";
char json[256];
std::string read;
bool parse(const char* text, size_t bytes) { read.assign(text, bytes); return bytes && text[0] == '{'; }
void file(const char* path, const char* text) { TEST_ASSERT_TRUE(test::writeFile(path, text, UINT(std::strlen(text)))); }
void folders() { for (const char* p : {"/openosc", "/openosc/UI"}) TEST_ASSERT_EQUAL(FR_OK, f_mkdir(p)); }
} // namespace

void setUp() {}
void tearDown() { f_unmount(""); }

void test_the_newest_verified_copy_wins_when_the_file_is_gone() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    folders();
    file(Previous, "{\"old\":1}");
    file(Temporary, "{\"new\":2}");
    bool archived = false;
    TEST_ASSERT_EQUAL(int(JsonProfile::Load::Current), int(JsonProfile::load(Path, Previous, json, sizeof json, archived, parse)));
    TEST_ASSERT_EQUAL_STRING("{\"new\":2}", read.c_str());
    // The rename the cut write did not do, done: no later write can truncate the only copy.
    TEST_ASSERT_EQUAL(FR_OK, f_stat(Path, nullptr));
    TEST_ASSERT_EQUAL(FR_NO_FILE, f_stat(Temporary, nullptr));
}

// The file itself present: a .tmp beside it (cut before the renames) is not taken over it.
void test_a_present_file_beats_a_temporary_copy() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    folders();
    file(Path, "{\"file\":1}");
    file(Temporary, "{\"tmp\":2}");
    bool archived = false;
    TEST_ASSERT_EQUAL(int(JsonProfile::Load::Current), int(JsonProfile::load(Path, Previous, json, sizeof json, archived, parse)));
    TEST_ASSERT_EQUAL_STRING("{\"file\":1}", read.c_str());
}

// An invalid .tmp (cut while it was written) is passed over, never archived: the next write replaces it.
void test_an_invalid_temporary_copy_is_passed_over() {
    test::RamDisk disk;
    TEST_ASSERT_TRUE(test::format(disk));
    TEST_ASSERT_TRUE(test::mount(disk));
    folders();
    file(Previous, "{\"old\":1}");
    file(Temporary, "x");
    bool archived = false;
    TEST_ASSERT_EQUAL(int(JsonProfile::Load::Previous), int(JsonProfile::load(Path, Previous, json, sizeof json, archived, parse)));
    TEST_ASSERT_EQUAL_STRING("{\"old\":1}", read.c_str());
    TEST_ASSERT_FALSE(archived);
}

void test_the_temporary_name_is_the_one_write_uses() {
    char name[JsonFiles::PathBytes];
    TEST_ASSERT_TRUE(JsonFiles::temporaryPath(Path, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING(Temporary, name);
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_newest_verified_copy_wins_when_the_file_is_gone);
    RUN_TEST(test_a_present_file_beats_a_temporary_copy);
    RUN_TEST(test_an_invalid_temporary_copy_is_passed_over);
    RUN_TEST(test_the_temporary_name_is_the_one_write_uses);
    return UNITY_END();
}
