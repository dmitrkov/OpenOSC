#pragma once
#include "openosc/power/battery.hpp"
#include "stm32h7xx_hal.h"

namespace openosc {
class BatteryMonitor {
public:
    // The status lines (PC9, charge status) become inputs first, so they are read also when the
    // ADC set-up fails (they would otherwise stay in their analog reset mode and read 0).
    bool initialize();
    void poll(uint32_t now);
    const power::BatteryState &state() const { return gauge_.state(); }
    bool externalKnown() const { return gauge_.externalKnown(); } // BatteryGauge::externalKnown.
    bool companionSettled() const { return gauge_.companionSettled(); } // BatteryGauge::companionSettled.
    void trim(int gainPermille, int offsetMv) { gauge_.trim(gainPermille, offsetMv); } // Display only (BatteryGauge::trim).
    uint16_t windowMillivolts() const { return gauge_.windowMillivolts(); } // BatteryGauge::windowMillivolts.
    // True once per run: the first poll that saw VDD under the PVD level (fork #21: shown only, no decision
    // yet). PVDO is sampled every 100 ms, so a shorter dip between polls is not seen.
    bool takeSupplyDip() { const bool dip=supplyDip_; supplyDip_=false; return dip; }
private:
    ADC_HandleTypeDef adc_{};
    power::BatteryGauge gauge_;
    uint32_t next_=0,started_=0;
    bool ready_=false,pending_=false;
    bool supplySeen_=false,supplyDip_=false;
};
} // namespace openosc
