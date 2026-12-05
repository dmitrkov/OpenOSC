#pragma once
#include "openosc/companion/protocol.hpp"
#include "openosc/ui/components/soft_keys.hpp"

namespace openosc::ui {
// A Wi-Fi mode's name, as the Wireless Module menu shows it.
constexpr TextId wifiModeName(companion::Mode mode) {
    using companion::Mode;
    return mode == Mode::Station ? TextId::CompanionStation : mode == Mode::AccessPoint ? TextId::CompanionAccessPoint : TextId::Off;
}
// The companion's power as its key shows it: asleep (or absent), waking or going to sleep, awake.
enum class WifiPower : uint8_t { Off, Busy, On };
// The quick Wi-Fi keys of a panel's rows (fork #6): F1 the companion's power, as the Wireless Module menu's
// Power row; F2, while it is awake, its Wi-Fi mode, Station and Access Point in turn (companion::nextMode).
inline void wifiKeys(SoftKeys &keys, WifiPower power, companion::Mode mode) {
    // Waking or going to sleep, F1 still acts: it puts a waking companion back to sleep.
    keys.keys[0] = {"Wi-Fi", power == WifiPower::On ? TextRef(TextId::On) : power == WifiPower::Off ? TextRef(TextId::Off) : TextRef("..."),
                    true};
    if (power == WifiPower::On) keys.keys[1] = {TextId::CompanionWifiMode, wifiModeName(mode), true};
}
} // namespace openosc::ui
