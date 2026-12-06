// What the Wireless Module sends next and how (fork #29, developer 2026-12-06): the number of the last file
// sent per kind, the files above it oldest first, the HTTP answers that wait for the network and the ones
// that skip a file, the size limit, the multipart body for Telegram and the webhook, the settings form.
#include "openosc/companion/upload_queue.hpp"
#include <cstring>
#include <string>
#include <unity.h>

using namespace openosc::companion;
using namespace openosc::companion::upload;

void setUp() {}
void tearDown() {}

// The first time, and after sending was switched on again, files already there are not sent.
void test_the_first_look_takes_the_highest_number() {
    Numbers numbers;
    TEST_ASSERT_TRUE(numbers.begin(1, 12));
    TEST_ASSERT_EQUAL(12, numbers.sent[1]);
    TEST_ASSERT_FALSE(numbers.begin(1, 15)); // Known now: 13 to 15 are sent.
    TEST_ASSERT_EQUAL(12, numbers.sent[1]);
    numbers.forget();
    TEST_ASSERT_TRUE(numbers.begin(1, 15));
    TEST_ASSERT_EQUAL(15, numbers.sent[1]);
}
// The newest files deleted, or the volume formatted: lower numbers again, which must still go.
void test_a_lower_highest_number_resets_the_kind() {
    Numbers numbers;
    numbers.begin(3, 40);
    TEST_ASSERT_TRUE(numbers.begin(3, 2));
    TEST_ASSERT_EQUAL(2, numbers.sent[3]);
}
// The oldest files above the last one sent, up to Picks::Capacity in order: after a file goes, the next one
// without reading the folder again.
void test_the_oldest_files_above_the_last_sent_go_first() {
    Picks picks;
    picks.consider(5, "SES00009.CSV", 9, 100);
    picks.consider(5, "SES00006.CSV", 6, 200);
    picks.consider(5, "SES00005.CSV", 5, 300); // Sent already.
    picks.consider(5, "SES00007.CSV", 7, 400);
    TEST_ASSERT_TRUE(picks.found());
    TEST_ASSERT_EQUAL(6, picks.front().number);
    TEST_ASSERT_EQUAL_STRING("SES00006.CSV", picks.front().name);
    TEST_ASSERT_EQUAL(200, picks.front().size);
    picks.pop();
    TEST_ASSERT_EQUAL(7, picks.front().number);
    picks.pop();
    TEST_ASSERT_EQUAL(9, picks.front().number);
    picks.pop();
    TEST_ASSERT_FALSE(picks.found());
    Picks none;
    none.consider(9, "SES00009.CSV", 9, 1);
    TEST_ASSERT_FALSE(none.found());
}
void test_more_files_than_kept_keep_the_oldest() {
    Picks picks;
    char name[16];
    for (uint32_t n = 30; n > 0; --n) {
        std::snprintf(name, sizeof name, "SCR%05lu.PNG", (unsigned long)n);
        picks.consider(0, name, n, n);
    }
    for (uint32_t n = 1; n <= Picks::Capacity; ++n) {
        TEST_ASSERT_EQUAL(n, picks.front().number);
        picks.pop();
    }
    TEST_ASSERT_FALSE(picks.found()); // Read the folder again for the rest.
}
// A folder's entries: the highest number of each kind's prefix (any extension, .TMP), the files sent.
void test_a_survey_of_a_folder() {
    Numbers numbers;
    numbers.begin(1, 4); // SES: up to 4 sent.
    numbers.begin(2, 9); // DMM: up to 9 sent.
    Survey survey;
    const char *folder = openosc::storage::Layout::Logs;
    survey.entry(folder, "SES00003.CSV", 10, false, numbers);
    survey.entry(folder, "SES00006.CSV", 20, false, numbers);
    survey.entry(folder, "SES00008.TMP", 30, false, numbers);  // Being written: counted, not sent.
    survey.entry(folder, "DMM00010.CSV", 40, false, numbers);
    survey.entry(folder, "DMM00011.TXT", 50, false, numbers);  // Another extension: counted.
    survey.entry(folder, "SES00099", 60, true, numbers);       // A folder.
    TEST_ASSERT_EQUAL(8, survey.highest[1]);
    TEST_ASSERT_EQUAL(11, survey.highest[2]);
    TEST_ASSERT_EQUAL(6, survey.picks[1].front().number);
    TEST_ASSERT_EQUAL(10, survey.picks[2].front().number);
    TEST_ASSERT_FALSE(survey.picks[0].found()); // Not this folder.
    Survey captures;
    captures.entry(openosc::storage::Layout::Captures, "CAP00005.RAW", 1, false, numbers);
    captures.entry(openosc::storage::Layout::Captures, "CAP00006.CSV.GZ", 2, false, numbers);
    TEST_ASSERT_EQUAL(6, captures.highest[3]);
    TEST_ASSERT_EQUAL(6, captures.picks[3].front().number); // The raw capture is not sent.
}
// A file one destination took, kept over the module's sleep: the other destination only (no duplicate).
void test_a_file_delivered_to_one_destination() {
    Delivery delivery;
    TEST_ASSERT_EQUAL(0, delivery.start(0x01000007));
    delivery.done(0);
    TEST_ASSERT_EQUAL(1, delivery.start(0x01000007)); // The same file again.
    TEST_ASSERT_EQUAL(0, delivery.start(0x01000008)); // The next one.
}
// The instrument busy (a recording, its own browser): pauses growing to five minutes.
void test_the_pause_for_a_busy_instrument_grows() {
    BusyPause pause;
    TEST_ASSERT_EQUAL(5000, pause.next());
    TEST_ASSERT_EQUAL(10000, pause.next());
    for (int i = 0; i < 20; ++i) pause.next();
    TEST_ASSERT_EQUAL(300000, pause.next());
    pause.clear();
    TEST_ASSERT_EQUAL(5000, pause.next());
}
void test_answers_that_wait_and_answers_that_skip() {
    TEST_ASSERT_EQUAL(int(Outcome::Sent), int(classify(200)));
    TEST_ASSERT_EQUAL(int(Outcome::Sent), int(classify(204)));
    // A redirect is the URL's fault, not the file's: it waits for a corrected URL instead of losing files.
    for (int status : {0, -1, 301, 302, 308, 408, 429, 500, 502, 503})
        TEST_ASSERT_EQUAL_MESSAGE(int(Outcome::Retry), int(classify(status)), std::to_string(status).c_str());
    for (int status : {400, 413})
        TEST_ASSERT_EQUAL_MESSAGE(int(Outcome::Skip), int(classify(status)), std::to_string(status).c_str());
}
// The destination's settings are wrong, not the file (developer 2026-12-06, after a test where Telegram's "chat
// not found" lost a screenshot): the file waits for corrected settings instead of being skipped.
void test_answers_about_the_settings_wait_for_new_settings() {
    const char *chat = R"({"ok":false,"error_code":400,"description":"Bad Request: chat not found"})";
    TEST_ASSERT_EQUAL(int(Outcome::Settings), int(classify(400, chat)));
    for (int status : {401, 403, 404})
        TEST_ASSERT_EQUAL_MESSAGE(int(Outcome::Settings), int(classify(status, "")), std::to_string(status).c_str());
    // The file itself: still skipped.
    TEST_ASSERT_EQUAL(int(Outcome::Skip), int(classify(413, "Request Entity Too Large")));
    TEST_ASSERT_EQUAL(int(Outcome::Skip), int(classify(400, R"({"ok":false,"description":"Bad Request: file is too big"})")));
    TEST_ASSERT_EQUAL(int(Outcome::Skip), int(classify(400, nullptr)));
    TEST_ASSERT_EQUAL(int(Outcome::Sent), int(classify(200, "{\"ok\":true}")));
}
// Three attempts 30 s apart; then the file waits for the next connection to the network.
void test_three_attempts_then_wait_for_the_network() {
    Retry retry;
    TEST_ASSERT_TRUE(retry.due(0));
    retry.failed(1000);
    TEST_ASSERT_FALSE(retry.due(30999));
    TEST_ASSERT_TRUE(retry.due(31000));
    retry.failed(31000);
    retry.failed(61000);
    TEST_ASSERT_TRUE(retry.stalled());
    TEST_ASSERT_FALSE(retry.due(10000000));
    retry.connected(); // Wi-Fi joined again, or the module woke.
    TEST_ASSERT_TRUE(retry.due(10000000));
    retry.failed(1);
    retry.done(); // Sent or skipped: the next file starts afresh.
    TEST_ASSERT_TRUE(retry.due(2));
}
void test_the_size_limit() {
    TEST_ASSERT_TRUE(withinLimit(1024 * 1024, 1024));
    TEST_ASSERT_FALSE(withinLimit(1024 * 1024 + 1, 1024));
    TEST_ASSERT_TRUE(withinLimit(0, 1));
}
void test_the_content_type_of_each_kind() {
    TEST_ASSERT_EQUAL_STRING("image/png", contentType("SCR00001-00000000.PNG"));
    TEST_ASSERT_EQUAL_STRING("text/csv", contentType("SES00001.CSV"));
    TEST_ASSERT_EQUAL_STRING("application/gzip", contentType("CAP00001.CSV.GZ"));
}
// RFC 7578: each part after "--boundary", the file's part last, "--boundary--" after its bytes.
void test_the_multipart_body() {
    const Field fields[] = {{"chat_id", "-1001234"}, {"caption", "SES00006.CSV"}};
    char head[512], tail[64];
    const size_t headSize = multipartHead(head, sizeof head, fields, 2, "document", "SES00006.CSV");
    const size_t tailSize = multipartTail(tail, sizeof tail);
    const std::string expected = std::string("--") + Boundary + "\r\n"
        "Content-Disposition: form-data; name=\"chat_id\"\r\n\r\n-1001234\r\n"
        "--" + Boundary + "\r\n"
        "Content-Disposition: form-data; name=\"caption\"\r\n\r\nSES00006.CSV\r\n"
        "--" + Boundary + "\r\n"
        "Content-Disposition: form-data; name=\"document\"; filename=\"SES00006.CSV\"\r\n"
        "Content-Type: text/csv\r\n\r\n";
    TEST_ASSERT_EQUAL_STRING(expected.c_str(), head);
    TEST_ASSERT_EQUAL(expected.size(), headSize);
    const std::string end = std::string("\r\n--") + Boundary + "--\r\n";
    TEST_ASSERT_EQUAL_STRING(end.c_str(), tail);
    TEST_ASSERT_EQUAL(end.size(), tailSize);
    TEST_ASSERT_EQUAL(0, multipartHead(head, 40, fields, 2, "document", "SES00006.CSV")); // Does not fit.
}
void test_the_settings_form() {
    Settings settings;
    TEST_ASSERT_TRUE(settings.valid()); // All empty and off.
    std::strcpy(settings.telegramToken, "123456789:AAH-abcdefghijklmnopqrstuvwxyz_0123");
    std::strcpy(settings.chatId, "-1001234567");
    TEST_ASSERT_TRUE(settings.valid());
    TEST_ASSERT_TRUE(settings.telegram());
    std::strcpy(settings.chatId, "@my_channel");
    TEST_ASSERT_TRUE(settings.valid());
    std::strcpy(settings.chatId, "12\"3");
    TEST_ASSERT_FALSE(settings.valid()); // Would break the multipart field.
    std::strcpy(settings.chatId, "123");
    std::strcpy(settings.telegramToken, "not a token");
    TEST_ASSERT_FALSE(settings.valid());
    settings = {};
    std::strcpy(settings.webhookUrl, "http://homeassistant.local:8123/api/webhook/osc");
    TEST_ASSERT_TRUE(settings.valid());
    TEST_ASSERT_TRUE(settings.webhook());
    std::strcpy(settings.webhookToken, "secret\r\nX-Injected: 1");
    TEST_ASSERT_FALSE(settings.valid()); // No header injection.
    std::strcpy(settings.webhookToken, "s3cr3t-token");
    std::strcpy(settings.webhookUrl, "ftp://example/");
    TEST_ASSERT_FALSE(settings.valid());
    std::strcpy(settings.webhookUrl, "https://example.com/hook");
    settings.limitKb = 0;
    TEST_ASSERT_FALSE(settings.valid());
    settings.limitKb = 1024;
    TEST_ASSERT_TRUE(settings.valid());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_first_look_takes_the_highest_number);
    RUN_TEST(test_a_lower_highest_number_resets_the_kind);
    RUN_TEST(test_the_oldest_files_above_the_last_sent_go_first);
    RUN_TEST(test_more_files_than_kept_keep_the_oldest);
    RUN_TEST(test_a_survey_of_a_folder);
    RUN_TEST(test_a_file_delivered_to_one_destination);
    RUN_TEST(test_the_pause_for_a_busy_instrument_grows);
    RUN_TEST(test_answers_that_wait_and_answers_that_skip);
    RUN_TEST(test_answers_about_the_settings_wait_for_new_settings);
    RUN_TEST(test_three_attempts_then_wait_for_the_network);
    RUN_TEST(test_the_size_limit);
    RUN_TEST(test_the_content_type_of_each_kind);
    RUN_TEST(test_the_multipart_body);
    RUN_TEST(test_the_settings_form);
    return UNITY_END();
}
