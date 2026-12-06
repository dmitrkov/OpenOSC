// The settings file on the whole storage stack (test/support/nor_stack.hpp). A running save writes
// settings.json only; SETCOPY, the copy a lost settings.json comes back from, is written at power-off
// (keepCopy), or every save would wear it with the file (fork #26, F4). Nothing is saved before a load
// read the files: the defaults of a session that could not read them would replace the settings still on
// the disk (fork #18). What was saved is what the next start reads, through the journal.
#include "nor_stack.hpp"
#include "openosc/settings/preferences_file.hpp"
#include "openosc/storage/json_files.hpp"
#include "openosc/storage/layout.hpp"
#include <unity.h>

using openosc::Preferences;
using openosc::PreferencesFile;
using openosc::storage::Layout;

namespace {
std::vector<uint8_t> file(const char* path) {
    std::vector<uint8_t> bytes;
    TEST_ASSERT_TRUE_MESSAGE(test::readFile(path, bytes), path);
    return bytes;
}
bool present(const char* path) {
    std::vector<uint8_t> bytes;
    return test::readFile(path, bytes);
}
} // namespace

void setUp() { test::format(); }
void tearDown() {}

// The first start on a fresh volume writes the defaults and their copy (the start-up repair).
void test_the_first_load_writes_the_defaults_and_their_copy() {
    auto stack = test::mounted();
    PreferencesFile settings(stack->fs);
    TEST_ASSERT_TRUE(settings.load());
    TEST_ASSERT_TRUE(file(Layout::SettingsFile) == file(Layout::SettingsCopy));
}

void test_a_running_save_leaves_the_copy_and_power_off_updates_it() {
    auto stack = test::mounted();
    PreferencesFile settings(stack->fs);
    TEST_ASSERT_TRUE(settings.load());
    const auto copy = file(Layout::SettingsCopy);
    Preferences changed = settings.values();
    changed.brightness = 30;
    TEST_ASSERT_TRUE(settings.save(changed));
    TEST_ASSERT_FALSE_MESSAGE(file(Layout::SettingsFile) == copy, "the save wrote nothing");
    TEST_ASSERT_TRUE_MESSAGE(file(Layout::SettingsCopy) == copy, "a running save wrote SETCOPY");
    settings.keepCopy(); // Power-off.
    TEST_ASSERT_TRUE(file(Layout::SettingsFile) == file(Layout::SettingsCopy));
}

void test_nothing_is_saved_before_a_load_reads_the_files() {
    auto stack = test::mounted();
    {
        PreferencesFile settings(stack->fs);
        TEST_ASSERT_TRUE(settings.load());
        Preferences saved = settings.values();
        saved.brightness = 30;
        TEST_ASSERT_TRUE(settings.save(saved));
    }
    const auto before = file(Layout::SettingsFile), copy = file(Layout::SettingsCopy);
    TEST_ASSERT_FALSE(before == copy); // The saved values are not in the copy yet: a write would show.
    PreferencesFile unread(stack->fs); // A session whose load never ran (or failed).
    TEST_ASSERT_FALSE(unread.save(Preferences{}));
    unread.keepCopy(); // Power-off.
    TEST_ASSERT_TRUE(file(Layout::SettingsFile) == before);
    TEST_ASSERT_TRUE(file(Layout::SettingsCopy) == copy);
    // A load that cannot read (no volume) keeps it so.
    TEST_ASSERT_TRUE(stack->fs.unmount());
    TEST_ASSERT_FALSE(unread.load());
    TEST_ASSERT_TRUE(stack->fs.mount());
    TEST_ASSERT_FALSE(unread.save(Preferences{}));
    unread.keepCopy();
    TEST_ASSERT_TRUE(file(Layout::SettingsFile) == before);
    TEST_ASSERT_TRUE(file(Layout::SettingsCopy) == copy);
}

// A power cut after the save: the next start reads the saved values.
void test_the_next_start_reads_what_was_saved() {
    {
        auto stack = test::mounted();
        PreferencesFile settings(stack->fs);
        TEST_ASSERT_TRUE(settings.load());
        Preferences changed = settings.values();
        changed.brightness = 30;
        TEST_ASSERT_TRUE(settings.save(changed));
        test::nor.operationsLeft = 0; // The power goes: nothing written after the save.
    }
    test::nor.restore();
    auto stack = test::mounted();
    PreferencesFile settings(stack->fs);
    TEST_ASSERT_TRUE(settings.load());
    TEST_ASSERT_FALSE(settings.restored());
    TEST_ASSERT_EQUAL_UINT32(30, settings.values().brightness);
}

// settings.json and its previous lost (fork #15's root damage): the copy brings the values back.
void test_a_lost_settings_file_comes_back_from_the_copy() {
    {
        auto stack = test::mounted();
        PreferencesFile settings(stack->fs);
        TEST_ASSERT_TRUE(settings.load());
        Preferences changed = settings.values();
        changed.brightness = 30;
        TEST_ASSERT_TRUE(settings.save(changed));
        settings.keepCopy();
        char previous[openosc::JsonFiles::PathBytes];
        TEST_ASSERT_TRUE(openosc::JsonFiles::previousPath(Layout::SettingsFile, previous, sizeof previous));
        TEST_ASSERT_EQUAL(FR_OK, f_unlink(Layout::SettingsFile));
        if (present(previous)) TEST_ASSERT_EQUAL(FR_OK, f_unlink(previous));
    }
    auto stack = test::mounted();
    PreferencesFile settings(stack->fs);
    TEST_ASSERT_TRUE(settings.load());
    TEST_ASSERT_TRUE(settings.restored());
    TEST_ASSERT_EQUAL_UINT32(30, settings.values().brightness);
    TEST_ASSERT_TRUE(present(Layout::SettingsFile)); // Written again from the copy.
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_the_first_load_writes_the_defaults_and_their_copy);
    RUN_TEST(test_a_running_save_leaves_the_copy_and_power_off_updates_it);
    RUN_TEST(test_nothing_is_saved_before_a_load_reads_the_files);
    RUN_TEST(test_the_next_start_reads_what_was_saved);
    RUN_TEST(test_a_lost_settings_file_comes_back_from_the_copy);
    return UNITY_END();
}
