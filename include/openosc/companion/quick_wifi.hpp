#pragma once
#include "openosc/companion/protocol.hpp"

namespace openosc::companion {
// The panels' Wi-Fi mode key (fork #6): Station and Access Point in turn, never Off (the power key turns
// Wi-Fi off). noNetwork: the companion refused Station for want of a saved network, so Access Point only.
constexpr Mode nextMode(Mode current, bool noNetwork) {
    return current == Mode::Station || noNetwork ? Mode::AccessPoint : Mode::Station;
}
}
