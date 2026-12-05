#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstdint>

namespace openosc::companion {
// The Wi-Fi mode the companion starts after the instrument wakes it (GitHub #422): the one the user chose
// last, saved in its NVS. A saved Station without a saved network, or a value no firmware writes, is Off:
// the companion never starts a radio the user did not choose.
constexpr Mode restoredMode(uint8_t saved, bool network) {
    if (saved == uint8_t(Mode::AccessPoint)) return Mode::AccessPoint;
    return saved == uint8_t(Mode::Station) && network ? Mode::Station : Mode::Off;
}
}
