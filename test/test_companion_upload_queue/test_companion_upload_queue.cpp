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
void test_the_oldest_file_above_the_last_sent_goes_first() {
    Pick pick;
    pick.consider(5, "SES00009.CSV", 9, 100);
    pick.consider(5, "SES00006.CSV", 6, 200);
    pick.consider(5, "SES00005.CSV", 5, 300); // Sent already.
    pick.consider(5, "SES00007.CSV", 7, 400);
    TEST_ASSERT_TRUE(pick.found());
    TEST_ASSERT_EQUAL(6, pick.number);
    TEST_ASSERT_EQUAL_STRING("SES00006.CSV", pick.name);
    TEST_ASSERT_EQUAL(200, pick.size);
    Pick none;
    none.consider(9, "SES00009.CSV", 9, 1);
    TEST_ASSERT_FALSE(none.found());
}
void test_answers_that_wait_and_answers_that_skip() {
    TEST_ASSERT_EQUAL(int(Outcome::Sent), int(classify(200)));
    TEST_ASSERT_EQUAL(int(Outcome::Sent), int(classify(204)));
    for (int status : {0, -1, 408, 429, 500, 502, 503})
        TEST_ASSERT_EQUAL_MESSAGE(int(Outcome::Retry), int(classify(status)), std::to_string(status).c_str());
    for (int status : {301, 400, 401, 403, 404, 413})
        TEST_ASSERT_EQUAL_MESSAGE(int(Outcome::Skip), int(classify(status)), std::to_string(status).c_str());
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
    RUN_TEST(test_the_oldest_file_above_the_last_sent_goes_first);
    RUN_TEST(test_answers_that_wait_and_answers_that_skip);
    RUN_TEST(test_three_attempts_then_wait_for_the_network);
    RUN_TEST(test_the_size_limit);
    RUN_TEST(test_the_content_type_of_each_kind);
    RUN_TEST(test_the_multipart_body);
    RUN_TEST(test_the_settings_form);
    return UNITY_END();
}
