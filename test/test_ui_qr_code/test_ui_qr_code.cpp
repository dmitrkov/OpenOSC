// The "Connect phone" page's QR code (ui::QrCode): the Wi-Fi join text phones' cameras read, and the code
// it encodes to, at most version 7 (45 modules).
#include "openosc/ui/components/qr_code.hpp"
#include "openosc/companion/protocol.hpp"
#include <cstring>
#include <unity.h>

using openosc::ui::QrCode;

void setUp() {}
void tearDown() {}

// The ZXing "WIFI:" format: T, S and P fields, ";;" at the end; \ ; , : " escaped with a backslash.
void test_wifi_text_escapes_reserved_characters() {
    char out[96];
    const size_t length = QrCode::wifi(out, sizeof out, "Net;1", "p:a\\b,\"c\"");
    TEST_ASSERT_EQUAL_STRING("WIFI:T:WPA;S:Net\\;1;P:p\\:a\\\\b\\,\\\"c\\\";;", out);
    TEST_ASSERT_EQUAL(std::strlen(out), length);
}
void test_wifi_text_without_a_password_is_open() {
    char out[64];
    TEST_ASSERT_EQUAL(std::strlen("WIFI:T:nopass;S:Open;;"), QrCode::wifi(out, sizeof out, "Open", ""));
    TEST_ASSERT_EQUAL_STRING("WIFI:T:nopass;S:Open;;", out);
    TEST_ASSERT_TRUE(QrCode::wifi(out, sizeof out, "Open", nullptr) > 0);
    TEST_ASSERT_EQUAL_STRING("WIFI:T:nopass;S:Open;;", out);
}
void test_wifi_text_that_does_not_fit_is_empty() {
    char out[16];
    std::memset(out, 'x', sizeof out);
    TEST_ASSERT_EQUAL(0, QrCode::wifi(out, sizeof out, "OpenOSC-FB92CC", "12345678"));
    TEST_ASSERT_EQUAL_STRING("", out);
    TEST_ASSERT_EQUAL(0, QrCode::wifi(out, 0, "a", "b")); // No room even for the terminator: untouched.
}
// The module's longest network name and password with every character escaped: the page's buffer holds that
// text, so "does not fit" there only ever means the code, never the buffer.
void test_wifi_bytes_hold_the_longest_escaped_text() {
    using openosc::companion::PasswordBytes;
    using openosc::companion::SsidBytes;
    char ssid[SsidBytes + 1], password[PasswordBytes + 1];
    std::memset(ssid, ';', SsidBytes);
    ssid[SsidBytes] = '\0';
    std::memset(password, '"', PasswordBytes);
    password[PasswordBytes] = '\0';
    const size_t bytes = QrCode::wifiBytes(SsidBytes, PasswordBytes);
    char text[256];
    TEST_ASSERT_TRUE(bytes <= sizeof text);
    const size_t length = QrCode::wifi(text, bytes, ssid, password);
    TEST_ASSERT_EQUAL(std::strlen("WIFI:T:WPA;S:") + 2 * SsidBytes + std::strlen(";P:") + 2 * PasswordBytes + std::strlen(";;"), length);
    TEST_ASSERT_EQUAL(bytes - 1, length); // Exactly: the text and its terminator.
    TEST_ASSERT_EQUAL(0, QrCode::wifi(text, bytes - 1, ssid, password));
}

// Byte-mode capacities at error correction L (ISO/IEC 18004, table 7): version 3 holds 53 bytes, version 5
// 106, version 7 154. A version has 4 * version + 17 modules a side.
void test_encode_picks_the_smallest_version() {
    QrCode code;
    TEST_ASSERT_TRUE(code.encode("WIFI:T:WPA;S:OpenOSC-FB92CC;P:12345678;;")); // 40 bytes: version 3.
    TEST_ASSERT_EQUAL(29, code.modules());
    TEST_ASSERT_TRUE(code.dark(0, 0)); // The top left finder pattern's corner.
    TEST_ASSERT_FALSE(code.dark(7, 7)); // Its separator.
}
void test_encode_fits_the_longest_plain_access_point_password() {
    char password[64];
    std::memset(password, 'a', 63);
    password[63] = '\0';
    char text[192];
    QrCode::wifi(text, sizeof text, "OpenOSC-FB92CC", password); // 95 bytes: version 5.
    QrCode code;
    TEST_ASSERT_TRUE(code.encode(text));
    TEST_ASSERT_EQUAL(37, code.modules());
}
void test_encode_refuses_more_than_version_7_and_empty_text() {
    char password[64];
    std::memset(password, ';', 63); // Every character escaped: 158 bytes.
    password[63] = '\0';
    char text[192];
    TEST_ASSERT_EQUAL(158, QrCode::wifi(text, sizeof text, "OpenOSC-FB92CC", password));
    QrCode code;
    TEST_ASSERT_TRUE(code.encode("x"));
    TEST_ASSERT_FALSE(code.encode(text)); // The page then shows the network and password as text only.
    TEST_ASSERT_EQUAL(0, code.modules());
    TEST_ASSERT_FALSE(code.dark(0, 0));
    TEST_ASSERT_FALSE(code.encode(""));
    TEST_ASSERT_FALSE(code.encode(nullptr));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_wifi_text_escapes_reserved_characters);
    RUN_TEST(test_wifi_text_without_a_password_is_open);
    RUN_TEST(test_wifi_text_that_does_not_fit_is_empty);
    RUN_TEST(test_wifi_bytes_hold_the_longest_escaped_text);
    RUN_TEST(test_encode_picks_the_smallest_version);
    RUN_TEST(test_encode_fits_the_longest_plain_access_point_password);
    RUN_TEST(test_encode_refuses_more_than_version_7_and_empty_text);
    return UNITY_END();
}
