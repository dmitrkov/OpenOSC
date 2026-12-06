// The on-screen keyboard of the Wi-Fi password page (ui::Keyboard): its layers hold every printable ASCII
// character, the selection wraps at the edges, the text stops at a WPA2 passphrase's 63 characters.
#include "openosc/ui/editors/keyboard.hpp"
#include <cstring>
#include <unity.h>

using openosc::ui::Keyboard;

void setUp() {}
void tearDown() {}

void test_keyboard_reaches_every_printable_ascii_character() {
    bool seen[128]{};
    Keyboard keys;
    for (unsigned layer = 0; layer < unsigned(Keyboard::Layer::Count); ++layer) {
        for (unsigned i = 0; i < Keyboard::Keys; ++i) {
            const char c = keys.key(i);
            TEST_ASSERT_TRUE(c >= 32 && c <= 126);
            seen[unsigned(c)] = true;
        }
        keys.nextLayer();
    }
    TEST_ASSERT_TRUE(keys.layer() == Keyboard::Layer::Lower); // Back where it began.
    for (unsigned c = 32; c <= 126; ++c) TEST_ASSERT_TRUE_MESSAGE(seen[c], "a printable character has no key");
}
void test_keyboard_moves_and_wraps() {
    Keyboard keys;
    TEST_ASSERT_EQUAL('q', keys.key(keys.selected()));
    keys.move(1, 0);
    TEST_ASSERT_EQUAL('w', keys.key(keys.selected()));
    keys.move(-2, 0); // Past the left edge: the row's last key.
    TEST_ASSERT_EQUAL('p', keys.key(keys.selected()));
    keys.move(1, 0);
    TEST_ASSERT_EQUAL('q', keys.key(keys.selected()));
    keys.move(0, -1);
    TEST_ASSERT_EQUAL('1', keys.key(keys.selected()));
    keys.move(0, -1); // Past the top: the bottom row.
    TEST_ASSERT_EQUAL('z', keys.key(keys.selected()));
    keys.move(0, 1);
    TEST_ASSERT_EQUAL('1', keys.key(keys.selected()));
    for (int i = 0; i < 40; ++i) keys.move(3, 7);
    TEST_ASSERT_TRUE(keys.selected() < Keyboard::Keys);
}
void test_keyboard_types_erases_and_stops_when_full() {
    Keyboard keys;
    TEST_ASSERT_FALSE(keys.erase());
    TEST_ASSERT_TRUE(keys.add());
    keys.nextLayer();
    TEST_ASSERT_TRUE(keys.add());
    TEST_ASSERT_EQUAL_STRING("qQ", keys.text());
    TEST_ASSERT_TRUE(keys.erase());
    TEST_ASSERT_EQUAL_STRING("q", keys.text());
    while (keys.length() < Keyboard::Capacity) TEST_ASSERT_TRUE(keys.add());
    TEST_ASSERT_FALSE(keys.add());
    TEST_ASSERT_EQUAL(Keyboard::Capacity, std::strlen(keys.text()));
    keys.clear();
    TEST_ASSERT_EQUAL(0, keys.length());
    TEST_ASSERT_EQUAL_STRING("", keys.text());
    TEST_ASSERT_TRUE(keys.layer() == Keyboard::Layer::Lower);
    TEST_ASSERT_EQUAL('q', keys.key(keys.selected()));
}
void test_keyboard_names_the_next_layer() {
    Keyboard keys;
    TEST_ASSERT_EQUAL_STRING("ABC", keys.nextLayerName());
    keys.nextLayer();
    TEST_ASSERT_EQUAL_STRING("#+=", keys.nextLayerName());
    keys.nextLayer();
    TEST_ASSERT_EQUAL_STRING("abc", keys.nextLayerName());
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_keyboard_reaches_every_printable_ascii_character);
    RUN_TEST(test_keyboard_moves_and_wraps);
    RUN_TEST(test_keyboard_types_erases_and_stops_when_full);
    RUN_TEST(test_keyboard_names_the_next_layer);
    return UNITY_END();
}
