#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstdint>

namespace openosc::ui {
// The status bar's Wi-Fi icon (GitHub #423), from the companion's own report: it never claims Internet
// access. Station shows the fan with one to three arcs from the RSSI, or with every arc muted while it has
// no address; Access Point has its own icon.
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
} // namespace openosc::ui
