#pragma once
#include <cstdint>

namespace openosc::scope {
// What a probe measures (GitHub #324). A current probe (a clamp) gives a voltage per ampere: its ratio
// is in amperes per volt, so the same scaling reads amperes.
enum class ProbeKind : uint8_t { Voltage, Current, Count };
// Probe presets shared by the channel editor and SCPI, in ascending order. Stored ratios remain
// numeric. A preset scales the readings only. The 10000:1 preset supports high-voltage probes
// such as the Hantek HT25 (issue #97).
class ProbeAttenuation {
public:
    static constexpr uint32_t Values[] = {1, 10, 20, 50, 100, 200, 500, 1000, 10000};
    // The largest numerator a saved ratio may have (the denominator keeps its own 1000 limit).
    static constexpr uint32_t MaximumNumerator = 10000;
    static constexpr unsigned Count = sizeof Values / sizeof Values[0];
    static constexpr bool contains(double factor) {
        for (auto value : Values) if (value == factor) return true;
        return false;
    }
    // The adjacent preset to a saved ratio, wrapping at either end. Comparing fractions keeps
    // non-preset ratios from settings meaningful until the user adjusts them.
    static constexpr uint32_t step(uint32_t numerator, uint32_t denominator, int direction) {
        if (!direction) return numerator;
        if (direction > 0) {
            for (auto value : Values) if (uint64_t(value) * denominator > numerator) return value;
            return Values[0];
        }
        for (unsigned i = Count; i-- > 0;)
            if (uint64_t(Values[i]) * denominator < numerator) return Values[i];
        return Values[Count - 1];
    }
};
// step() and the editor's option order rely on ascending presets that a saved ratio may hold.
static_assert([] {
    uint32_t previous = 0;
    for (const uint32_t value : ProbeAttenuation::Values) {
        if (value <= previous || value > ProbeAttenuation::MaximumNumerator) return false;
        previous = value;
    }
    return true;
}(), "Probe presets must ascend within the saved ratio limit");
} // namespace openosc::scope
