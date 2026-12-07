// The status bar's Wi-Fi icon (GitHub #423): which icon the companion's report gives
// (include/openosc/ui/wifi_icon.hpp) and where it goes (include/openosc/ui/components/status_bar_layout.hpp).
#include "openosc/ui/wifi_icon.hpp"
#include "openosc/ui/components/status_bar_layout.hpp"
#include <unity.h>

using namespace openosc;
using companion::Mode;
using ui::WifiIcon;
using Layout = ui::StatusBarLayout;

void setUp() {}
void tearDown() {}

namespace {
constexpr uint8_t Connected = companion::Flag::Connected, Joining = companion::Flag::Joining;
constexpr int NoSignal = companion::SignalUnavailable;

// No link (asleep, off, no module) or Wi-Fi Off: no icon, whatever the last report said.
void test_hidden_without_wifi() {
    TEST_ASSERT_EQUAL(int(WifiIcon::Hidden), int(ui::wifiIcon(false, Mode::Station, Connected, -50)));
    TEST_ASSERT_EQUAL(int(WifiIcon::Hidden), int(ui::wifiIcon(true, Mode::Off, 0, NoSignal)));
}
void test_access_point() {
    TEST_ASSERT_EQUAL(int(WifiIcon::AccessPoint), int(ui::wifiIcon(true, Mode::AccessPoint, 0, NoSignal)));
    TEST_ASSERT_EQUAL(int(WifiIcon::AccessPoint), int(ui::wifiIcon(true, Mode::AccessPoint, Connected, -40)));
}
// Station without an address (joining, or the network lost): every arc muted.
void test_station_not_connected() {
    TEST_ASSERT_EQUAL(int(WifiIcon::Joining), int(ui::wifiIcon(true, Mode::Station, Joining, NoSignal)));
    TEST_ASSERT_EQUAL(int(WifiIcon::Joining), int(ui::wifiIcon(true, Mode::Station, 0, -50)));
}
// Arcs from signalQuality(): from -60 dBm good, from -75 dBm fair, below weak (as the menu's signal row).
void test_station_arcs_follow_the_signal() {
    TEST_ASSERT_EQUAL(int(WifiIcon::Good), int(ui::wifiIcon(true, Mode::Station, Connected, -60)));
    TEST_ASSERT_EQUAL(int(WifiIcon::Fair), int(ui::wifiIcon(true, Mode::Station, Connected, -61)));
    TEST_ASSERT_EQUAL(int(WifiIcon::Fair), int(ui::wifiIcon(true, Mode::Station, Connected, -75)));
    TEST_ASSERT_EQUAL(int(WifiIcon::Weak), int(ui::wifiIcon(true, Mode::Station, Connected, -76)));
    // Connected with no reading yet: the least it can claim.
    TEST_ASSERT_EQUAL(int(WifiIcon::Weak), int(ui::wifiIcon(true, Mode::Station, Connected, NoSignal)));
}
// Connected (fork #53, asked for in GitHub #423): a Station with an address, an Access Point with a client.
// The icon then takes the theme's accent, else its muted colour; local only, it says nothing of the Internet.
void test_connected_with_an_address_or_a_client() {
    TEST_ASSERT_TRUE(ui::wifiConnected(true, Mode::Station, Connected, 0));
    TEST_ASSERT_FALSE(ui::wifiConnected(true, Mode::Station, Joining, 0));
    TEST_ASSERT_FALSE(ui::wifiConnected(true, Mode::Station, 0, 3)); // Clients of an earlier Access Point.
    TEST_ASSERT_TRUE(ui::wifiConnected(true, Mode::AccessPoint, 0, 1));
    TEST_ASSERT_FALSE(ui::wifiConnected(true, Mode::AccessPoint, 0, 0));
    // The module sets the flag from its own address too (Network::ipv4 of the access point): not a client.
    TEST_ASSERT_FALSE(ui::wifiConnected(true, Mode::AccessPoint, Connected, 0));
    TEST_ASSERT_FALSE(ui::wifiConnected(true, Mode::Off, Connected, 1));
    TEST_ASSERT_FALSE(ui::wifiConnected(false, Mode::Station, Connected, 0)); // Asleep: the last report says nothing.
    TEST_ASSERT_FALSE(ui::wifiConnected(false, Mode::AccessPoint, 0, 2));
}
// Without USB, Wi-Fi takes USB's place and nothing moves; beside USB, it and the trigger and counter
// move left by one icon and its gap.
void test_place_without_usb() {
    TEST_ASSERT_EQUAL(Layout::Usb.x, Layout::wifiX(Layout::Usb.x, false));
    TEST_ASSERT_EQUAL(Layout::UsbDense.x, Layout::wifiX(Layout::UsbDense.x, false));
    TEST_ASSERT_EQUAL(Layout::Fps.x, Layout::shifted(Layout::Fps, false).x);
    TEST_ASSERT_EQUAL(Layout::Trigger.x, Layout::shifted(Layout::Trigger, false).x);
}
void test_place_beside_usb() {
    const int wifi = Layout::wifiX(Layout::Usb.x, true);
    TEST_ASSERT_EQUAL(Layout::Usb.x - Layout::IconGap, wifi + Layout::Usb.width);
    TEST_ASSERT_EQUAL(wifi - Layout::Gap, Layout::shifted(Layout::Fps, true).right());
    TEST_ASSERT_EQUAL(Layout::shifted(Layout::Fps, true).x - Layout::Gap, Layout::shifted(Layout::Trigger, true).right());
    TEST_ASSERT_EQUAL(Layout::Fps.width, Layout::shifted(Layout::Fps, true).width);
}
// "SGL WAIT" (64 px) keeps the trigger where it stands; beside USB a pill up to 52 px keeps it.
void test_trigger_room() {
    TEST_ASSERT_TRUE(Layout::trigger(Layout::StatusX + 64, false));
    TEST_ASSERT_FALSE(Layout::trigger(Layout::StatusX + 64, true));
    TEST_ASSERT_TRUE(Layout::trigger(Layout::StatusX + 52, true));
    TEST_ASSERT_FALSE(Layout::trigger(Layout::StatusX + 53, true));
}
} // namespace

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_hidden_without_wifi);
    RUN_TEST(test_access_point);
    RUN_TEST(test_station_not_connected);
    RUN_TEST(test_station_arcs_follow_the_signal);
    RUN_TEST(test_connected_with_an_address_or_a_client);
    RUN_TEST(test_place_without_usb);
    RUN_TEST(test_place_beside_usb);
    RUN_TEST(test_trigger_room);
    return UNITY_END();
}
