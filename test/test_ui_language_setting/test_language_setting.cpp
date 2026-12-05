// Settings > Language in the preferences file (display.language, scripts/i18n.py codes):
// - English is written as older files have it (no key) and read from a file without the key;
// - another language is written by its code and read back;
// - an unknown code (also a known one with an embedded NUL), a value that is not a text, or null reads
//   as English, and the rest of the file
//   is still taken (the language is never a reason to refuse settings).
#include "openosc/i18n/text.hpp"
#include "openosc/settings/preferences_json.hpp"
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc;

namespace {
char buffer[32768];

std::string encode(const Preferences &prefs) {
    const size_t bytes = PreferencesJson::encode(prefs, buffer, sizeof buffer);
    TEST_ASSERT_GREATER_THAN_UINT(0, bytes);
    return std::string(buffer, bytes);
}
Preferences parse(const std::string &json) {
    Preferences prefs;
    prefs.language = 0xFF; // Whatever the file says replaces it.
    TEST_ASSERT_TRUE_MESSAGE(PreferencesJson::parse(json.data(), json.size(), prefs), "settings refused");
    return prefs;
}
std::string replaced(std::string json, const std::string &from, const std::string &to) {
    const auto at = json.find(from);
    TEST_ASSERT_TRUE(at != std::string::npos);
    return json.replace(at, from.size(), to);
}
} // namespace

void setUp() {}
void tearDown() {}

void test_english_is_written_as_older_files() {
    Preferences prefs;
    prefs.brightness = 33;
    const auto json = encode(prefs);
    TEST_ASSERT_TRUE(json.find("\"language\"") == std::string::npos);
    const auto read = parse(json);
    TEST_ASSERT_EQUAL_UINT8(i18n::English, read.language);
    TEST_ASSERT_EQUAL_UINT32(33, read.brightness);
    TEST_ASSERT_TRUE(read.valid());
}

void test_languages_round_trip() {
    for (unsigned l = 0; l < i18n::languageCount(); ++l) {
        Preferences prefs;
        prefs.language = uint8_t(l);
        const auto read = parse(encode(prefs));
        TEST_ASSERT_EQUAL_UINT8(l, read.language);
        TEST_ASSERT_TRUE(read.valid());
    }
}

void test_unknown_values_read_as_english() {
    Preferences prefs;
    prefs.language = i18n::find("ru");
    prefs.brightness = 41;
    const auto json = encode(prefs);
    const std::string key = json.find("\"language\": \"ru\"") != std::string::npos ? "\"language\": \"ru\"" : "\"language\":\"ru\"";
    for (const char *value : {"\"language\": \"xx\"", "\"language\": 5", "\"language\": null", "\"language\": \"\"", "\"language\": [\"ru\"]", "\"language\": \"zz-ZZ\"",
                              // A known code followed by an embedded NUL is another, unknown code.
                              "\"language\": \"es\\u0000invalid\"", "\"language\": \"es\\u0000\"", "\"language\": \"\\u0000es\""}) {
        const auto read = parse(replaced(json, key, value));
        TEST_ASSERT_EQUAL_UINT8_MESSAGE(i18n::English, read.language, value);
        TEST_ASSERT_EQUAL_UINT32(41, read.brightness); // The other settings are kept.
    }
    TEST_ASSERT_EQUAL_UINT8(i18n::find("zh-CN"), parse(replaced(json, key, "\"language\": \"ZH-cn\"")).language); // Any case.
    TEST_ASSERT_EQUAL_UINT8(i18n::find("es"), parse(replaced(json, key, "\"language\": \"es\"")).language);
}

// fork #17: a newer firmware's language (a code this one does not have) reads as English and is written
// back as it was, so returning to that firmware finds it again; a language chosen here replaces it.
void test_a_foreign_language_code_survives_a_save() {
    const auto json = replaced(encode([] { Preferences p; p.language = i18n::find("de"); return p; }()), "\"de\"", "\"xx-YY\"");
    Preferences prefs;
    char foreign[PreferencesJson::ForeignLanguageBytes] = "";
    TEST_ASSERT_TRUE(PreferencesJson::parse(json.data(), json.size(), prefs, foreign));
    TEST_ASSERT_EQUAL_UINT8(i18n::English, prefs.language);
    TEST_ASSERT_EQUAL_STRING("xx-YY", foreign);
    const size_t bytes = PreferencesJson::encode(prefs, buffer, sizeof buffer, true, foreign);
    TEST_ASSERT_TRUE(std::string(buffer, bytes).find("\"language\": \"xx-YY\"") != std::string::npos);
    prefs.language = i18n::find("uk");
    const size_t chosen = PreferencesJson::encode(prefs, buffer, sizeof buffer, true, foreign);
    TEST_ASSERT_TRUE(std::string(buffer, chosen).find("\"language\": \"uk\"") != std::string::npos);
}

// Only a code that looks like one is kept: anything else stays English, as before. 15 characters fit
// ForeignLanguageBytes with its NUL; 16 do not.
void test_a_foreign_value_that_is_no_code_is_not_kept() {
    const auto base = encode([] { Preferences p; p.language = i18n::find("de"); return p; }());
    {
        const auto json = replaced(base, "\"de\"", "\"abcdefghijklmno\"");
        Preferences prefs;
        char foreign[PreferencesJson::ForeignLanguageBytes] = "";
        TEST_ASSERT_TRUE(PreferencesJson::parse(json.data(), json.size(), prefs, foreign));
        TEST_ASSERT_EQUAL_STRING("abcdefghijklmno", foreign);
    }
    for (const char *value : {"\"xx yy\"", "\"abcdefghijklmnop\"", "\"\"", "42"}) {
        const auto json = replaced(base, "\"de\"", value);
        Preferences prefs;
        char foreign[PreferencesJson::ForeignLanguageBytes] = "set";
        TEST_ASSERT_TRUE(PreferencesJson::parse(json.data(), json.size(), prefs, foreign));
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", foreign, value);
    }
}

void test_invalid_index_is_not_valid() {
    Preferences prefs;
    prefs.language = uint8_t(i18n::LanguageCount);
    TEST_ASSERT_FALSE(prefs.valid());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_english_is_written_as_older_files);
    RUN_TEST(test_languages_round_trip);
    RUN_TEST(test_unknown_values_read_as_english);
    RUN_TEST(test_invalid_index_is_not_valid);
    RUN_TEST(test_a_foreign_language_code_survives_a_save);
    RUN_TEST(test_a_foreign_value_that_is_no_code_is_not_kept);
    return UNITY_END();
}
