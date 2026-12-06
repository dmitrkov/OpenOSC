#pragma once
#include <cstdint>

namespace openosc::companion {
// The companion runs from the cell (its 5V pin through the module's 3.3 V LDO, fork #22). Under MinimumMv
// the cell is too low for it and stays so until it is back at MinimumMv + HysteresisMv. The level is the
// battery's shown one (BatteryState::millivolts: filtered, with the display trim); one not measured yet
// changes nothing.
class SupplyGate {
public:
    // Provisional: replace with the level measured on the instrument where the companion browns out under
    // Wi-Fi transmission. Above BatteryGauge::LowMv, so the companion sleeps before the low-battery countdown.
    static constexpr uint16_t MinimumMv = 3500, HysteresisMv = 100;
    bool update(bool measured, uint16_t millivolts) {
        if (!measured) return low_;
        if (millivolts < MinimumMv) low_ = true;
        else if (millivolts >= MinimumMv + HysteresisMv) low_ = false;
        return low_;
    }
    bool low() const { return low_; }
private:
    bool low_ = false;
};
}
