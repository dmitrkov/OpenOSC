#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstdint>

namespace openosc::ui {
// The status bar's Wi-Fi icon (GitHub #423), from the companion's own report: it never claims Internet
// access. Station shows the fan with one to three arcs from the RSSI, or with every arc muted while it has
// no address; Access Point has its own icon. Its colour tells whether anything is connected (wifiConnected).
enum class WifiIcon : uint8_t { Hidden, AccessPoint, Joining, Weak, Fair, Good };

// linked: the companion link is on (asleep, off or absent, the last report says nothing).
constexpr WifiIcon wifiIcon(bool linked, companion::Mode mode, uint8_t flags, int rssi) {
    using companion::Mode;
    if (!linked || mode == Mode::Off) return WifiIcon::Hidden;
    if (mode == Mode::AccessPoint) return WifiIcon::AccessPoint;
    if (!(flags & companion::Flag::Connected)) return WifiIcon::Joining;
    switch (companion::signalQuality(rssi)) { // No reading yet: the least it can claim.
    case companion::SignalQuality::Good: return WifiIcon::Good;
    case companion::SignalQuality::Fair: return WifiIcon::Fair;
    default: return WifiIcon::Weak;
    }
}
// Connected (fork #53): a Station with an address, an Access Point with a client. The icon then takes the
// theme's accent, else its muted colour. Local only: as the icon, it says nothing of the Internet. An Access
// Point reports Flag::Connected for its own address, so only its clients count.
constexpr bool wifiConnected(bool linked, companion::Mode mode, uint8_t flags, uint8_t apClients) {
    using companion::Mode;
    if (!linked) return false;
    return mode == Mode::Station ? bool(flags & companion::Flag::Connected) : mode == Mode::AccessPoint && apClients != 0;
}
} // namespace openosc::ui
