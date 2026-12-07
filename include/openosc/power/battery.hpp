#pragma once
#include <cstdint>

namespace openosc::power {
struct BatteryState {
    uint8_t bars=0;
    bool valid=false,low=false,external=false;
    bool full=false; // Digital charge status HIGH while PC9 is HIGH, independent of the measured level.
    uint16_t millivolts=0; // The factory ADC scale with the instrument's trim (BatteryGauge::trim): an estimate.
    uint8_t percent=0;
    bool measured=false;
    bool critical=false; // Under BatteryGauge::CriticalMv: LowBatteryPolicy powers off without a countdown.
    bool companionLow=false; // Under BatteryGauge::CompanionMv: too low for the wireless companion (fork #22).
};

// PC4 through the factory's divider scale: an estimate, not a calibrated reading. Levels are for a
// 1S Li-ion cell under the instrument's own load. Two separate paths from each 2 s window average:
// - bars, volts and percent follow a slow filter (about 8 s), the bars with HysteresisMv;
// - the low verdict (LowBatteryPolicy's input) takes LowWindows consecutive raw windows under LowMv, also
//   with PC9 high (it can stick high on battery, GitHub #23), and clears after LowWindows consecutive ones at
//   LowMv + HysteresisMv or more. With PC9 high, charging clears it at once and a window under NoCellMv (no
//   cell on PC4) is skipped: it keeps a verdict made and ends the runs toward one. A start-up sag of one
//   window, or the filter still settling from it, never makes the battery low.
// - the critical verdict (fork #21) takes CriticalWindows consecutive raw windows under CriticalMv; it is also
//   low, ends with the low verdict, and LowBatteryPolicy then powers off at once.
// - the companion verdict (fork #22): the cell too low for the wireless companion, LowWindows consecutive
//   windows under CompanionMv, cleared at CompanionMv + CompanionHysteresisMv. Unlike the low verdict it is
//   judged while charging too; only a window with no cell on PC4 is skipped.
// The instrument's display trim (Settings > Device > Power, GitHub #107) corrects the filtered value
// for bars, volts and percent: shown = factory * (1000 + gain) / 1000 + offset. Set it against an
// external meter to account for the PC4 divider and power path. The low verdict stays on the factory
// scale: no trim moves the automatic shutdown.
class BatteryGauge {
public:
    static constexpr uint16_t BarMv[4] = {3520, 3660, 3810, 3960}; // At or above: 2, 3, 4, 5 bars (20/40/60/80 %).
    static constexpr uint16_t LowMv = 3400; // The factory firmware's cutoff.
    static constexpr uint16_t FullMv = 4200;
    static constexpr uint16_t TopMv = 4120; // 100 %: a full cell a few minutes off the charger, under load.
    static constexpr uint16_t HysteresisMv = 40;
    static constexpr uint16_t NoCellMv = 3000; // A running cell browns the meter out before this.
    static constexpr uint16_t ShownStepMv = 20; // Display deadband, except at the FullMv and TopMv boundaries.
    static constexpr unsigned Window = 20;      // Samples per average: 2 s at the 100 ms poll.
    static constexpr uint8_t LowWindows = 3;   // 6 s of consecutive raw windows for a low verdict (and to clear it).
    // Provisional (fork #21): replace with the level measured on the instrument where it browns out under load.
    static constexpr uint16_t CriticalMv = 3300;
    static constexpr uint8_t CriticalWindows = 2; // 4 s: a critical verdict, also low, before LowWindows.
    // Provisional (fork #22): replace with the level measured on the instrument where the companion (its 5V pin
    // through the module's 3.3 V LDO) browns out under Wi-Fi transmission. Above LowMv, so the companion
    // sleeps before the low-battery countdown begins.
    static constexpr uint16_t CompanionMv = 3500, CompanionHysteresisMv = 100;
    static_assert(CompanionMv > LowMv, "The companion must sleep before the low-battery countdown");
    static constexpr int TrimGainPermille = 100, TrimOffsetMv = 250; // The trim's bounds: +-10.0 %, +-250 mV.
    static constexpr bool trimValid(int gainPermille, int offsetMv) {
        return gainPermille >= -TrimGainPermille && gainPermille <= TrimGainPermille &&
               offsetMv >= -TrimOffsetMv && offsetMv <= TrimOffsetMv;
    }

    const BatteryState &state() const { return state_; }
    // The last raw window on the factory scale, as the verdicts see it (no filter, no trim); 0 before one.
    uint16_t windowMillivolts() const { return window_; }
    // PC9 has completed its first debounce: state().external is an observation from then on.
    bool externalKnown() const { return known_; }
    // state().companionLow can be acted on (fork #52: the start waits for it before it wakes the companion):
    // a first window is in, and no run under CompanionMv is on its way to the verdict.
    bool companionSettled() const { return state_.measured && (companion_.on || !companion_.under); }
    // A new trim shows at once on a measured level (no deadband, no new window); out of bounds: none.
    void trim(int gainPermille, int offsetMv) {
        if (!trimValid(gainPermille, offsetMv)) gainPermille = offsetMv = 0;
        if (gainPermille == gain_ && offsetMv == offset_) return;
        gain_ = int8_t(gainPermille); offset_ = int16_t(offsetMv);
        if (state_.measured) show(uint16_t((filtered_+8)/16), true);
    }
    void digital(bool external,bool chargeStatusHigh) {
        const uint8_t bits=uint8_t(external)|(uint8_t(chargeStatusHigh)<<1);
        if (bits!=candidate_) { candidate_=bits; stable_=1; }
        else if (stable_<11) ++stable_;
        if (stable_==11) {
            known_=true;
            if (state_.external!=external) { sum_=0; averaged_=0; restartRuns(); companion_.under=companion_.over=0; } // A new power path: fresh verdicts.
            // A plug-in ends a countdown at once; with PC9 stuck high it shows only as charging.
            if (external && (!state_.external || !chargeStatusHigh)) { unqualify(); state_.low=state_.critical=false; }
            state_.external=external; state_.full=external && chargeStatusHigh;
            if (!state_.measured) unqualify();
        }
    }
    void sample(uint16_t raw) {
        if (raw>4095) return;
        sum_+=raw;
        if (++averaged_<Window) return;
        const int32_t mv=int32_t(sum_*AdcScaleMv/AdcScaleCounts/Window);
        sum_=0; averaged_=0; window_=uint16_t(mv);
        filtered_=state_.measured ? filtered_+(mv*16-filtered_)/4 : mv*16; // 1/16 mV; about 8 s to settle.
        if (!state_.measured) unqualify();
        const bool cell=!state_.external || mv>=NoCellMv; // Else no cell on PC4: no verdict, the runs around it not consecutive.
        // Also while charging: the companion hangs on the cell, whatever powers the instrument.
        if (cell) companion_.step(mv,CompanionMv,CompanionMv+CompanionHysteresisMv,LowWindows);
        else companion_.under=companion_.over=0;
        if (state_.external && !state_.full) unqualify(); // Charging: a flat cell on precharge reads under LowMv for minutes.
        else if (cell) qualify(mv);
        else restartRuns();
        show(uint16_t((filtered_+8)/16), !state_.valid || !state_.measured);
    }
    static uint8_t percent(uint32_t millivolts) {
        // Run time left on a ZT703S discharge (FFT at full rate, 5.8 h to LowMv).
        static constexpr struct { uint16_t mv; uint8_t pct; } curve[]={
            {LowMv,0},{3450,8},{3500,16},{3550,25},{3600,33},{3650,39},{3700,47},{3750,52},{3800,59},{3850,66},
            {3900,72},{3950,79},{4000,89},{4050,96},{TopMv,100}};
        if (millivolts<=curve[0].mv) return 0;
        for (unsigned i=1;i<sizeof curve/sizeof curve[0];++i)
            if (millivolts<curve[i].mv)
                return uint8_t(curve[i-1].pct+(millivolts-curve[i-1].mv)*(curve[i].pct-curve[i-1].pct)/(curve[i].mv-curve[i-1].mv));
        return 100;
    }
private:
    static constexpr uint32_t AdcScaleMv = 5000, AdcScaleCounts = 4166;
    // The nearest ADC code to 4.20 V converts back to 4199 mV on the factory scale.
    static constexpr uint32_t FullCode = (FullMv * AdcScaleCounts + AdcScaleMv / 2) / AdcScaleMv;
    static constexpr uint16_t FullCodeMv = FullCode * AdcScaleMv / AdcScaleCounts;
    static uint8_t level(int32_t mv) {
        uint8_t bars=1;
        for (auto threshold:BarMv) if (mv>=threshold) ++bars;
        return bars;
    }
    // `windows` consecutive raw windows under `level` make the verdict, as many at `clearAt` or more end it.
    struct Verdict {
        uint8_t under=0,over=0;
        bool on=false;
        void step(int32_t raw,int32_t level,int32_t clearAt,uint8_t windows) {
            under=raw<level ? uint8_t(under<windows ? under+1 : windows) : 0;
            over=raw>=clearAt ? uint8_t(over<windows ? over+1 : windows) : 0;
            if (under>=windows) on=true;
            else if (over>=windows) on=false;
        }
    };
    void qualify(int32_t raw) { // The raw window's verdicts, independent of the filter.
        low_.step(raw,LowMv,LowMv+HysteresisMv,LowWindows);
        criticalRun_=raw<CriticalMv ? uint8_t(criticalRun_<CriticalWindows ? criticalRun_+1 : CriticalWindows) : 0;
        if (criticalRun_>=CriticalWindows) low_.on=critical_=true;
        else if (!low_.on) critical_=false; // A critical verdict ends with the low one.
    }
    void restartRuns() { low_.under=low_.over=criticalRun_=0; } // The low and critical runs.
    void unqualify() { restartRuns(); low_.on=critical_=false; }
    uint16_t corrected(uint16_t factory) const {
        const int32_t mv = (int32_t(factory) * (1000 + gain_) + 500) / 1000 + offset_;
        return uint16_t(mv < 0 ? 0 : mv);
    }
    // `factory`: the filtered level on the factory scale; fresh: shown as it is (a first level, a new trim).
    void show(uint16_t factory, bool fresh) {
        if (factory == FullCodeMv) factory = FullMv;
        const uint16_t mv = corrected(factory);
        if (fresh) {
            state_.bars=level(mv);
            state_.millivolts=mv;
        } else {
            const uint8_t up=level(int32_t(mv)-HysteresisMv), down=level(int32_t(mv)+HysteresisMv);
            if (up>state_.bars) state_.bars=up;
            else if (down<state_.bars) state_.bars=down;
            // Crossing 4.20 V (full) or TopMv (100 %) shows at once: the deadband would hold the step before it.
            const bool fullChanged = (mv >= FullMv) != (state_.millivolts >= FullMv) || (mv >= TopMv) != (state_.millivolts >= TopMv);
            if (fullChanged || mv>=state_.millivolts+ShownStepMv || mv+ShownStepMv<=state_.millivolts) state_.millivolts=mv;
        }
        state_.low=low_.on;
        state_.critical=critical_;
        state_.companionLow=companion_.on;
        state_.percent=percent(state_.millivolts);
        if (state_.external && !state_.full && state_.percent==100) state_.percent=99; // Charging until PC11 says full.
        state_.valid=state_.measured=true;
    }
    BatteryState state_;
    uint8_t candidate_=0,stable_=0,averaged_=0;
    int8_t gain_=0;
    int16_t offset_=0;
    uint16_t window_=0;
    uint32_t sum_=0;
    int32_t filtered_=0;
    Verdict low_,companion_;
    uint8_t criticalRun_=0;
    bool critical_=false,known_=false;
};

// A low cell: the warning at once, the power-off CountdownMs later; a critical cell: the power-off at once.
// The power-off repeats every 5 s until the shutdown takes it.
class LowBatteryPolicy {
public:
    static constexpr uint32_t CountdownMs = 20000;
    struct State { bool warning=false,powerOff=false; };
    State poll(const BatteryState &battery,uint32_t now) {
        if (!battery.valid || !battery.low) { active_=false; return {}; }
        if (!active_) { active_=true; began_=retryAt_=now; warned_=offSent_=false; }
        State result;
        if (!warned_ && !battery.critical) { result.warning=true; warned_=true; }
        if ((battery.critical || uint32_t(now-began_)>=CountdownMs) && (!offSent_ || uint32_t(now-retryAt_)>=5000)) {
            result.powerOff=true; offSent_=true; retryAt_=now;
        }
        return result;
    }
private:
    uint32_t began_=0,retryAt_=0;
    bool active_=false,warned_=false,offSent_=false;
};
} // namespace openosc::power
