#pragma once
#include "openosc/companion/protocol.hpp"
#include <cstdint>

namespace openosc::companion {
// The Wi-Fi mode the companion starts when Power wakes it (GitHub #422): the one the user chose last, saved in
// its NVS. A value no firmware writes is Off. Station without a saved network is refused where every mode is
// started (Network::mode), so the companion stays Off.
constexpr Mode restoredMode(uint8_t saved) {
    return saved == uint8_t(Mode::Station) || saved == uint8_t(Mode::AccessPoint) ? Mode(saved) : Mode::Off;
}
}
