#pragma once
#include "openosc/acquisition/frame.hpp"

namespace openosc::scope {
enum class SpectrumWindow : uint8_t { Rectangular,Hann,Hamming,Blackman };
enum class SpectrumScale : uint8_t { Linear,Dbfs };
struct SpectrumOptions {
    SpectrumWindow window=SpectrumWindow::Hann;
    SpectrumScale scale=SpectrumScale::Dbfs;
    uint8_t channel=0;
    // Keep the option bytes aligned as before inside the plot settings.
    bool removeDc : 1;
    bool fullRate : 1;
    bool thd : 1;
    // FFT averages (GitHub #335): 1 (Off), 4, 16 or 64 frames in the shown running power mean.
    uint8_t averages=1;
    constexpr SpectrumOptions() : removeDc(true), fullRate(false), thd(false) {}
    static constexpr bool validAverages(unsigned n) { return n==1 || n==4 || n==16 || n==64; }
    bool valid() const { return unsigned(window)<4 && unsigned(scale)<2 && channel<2 && validAverages(averages); }
    // Transform and plot scale. Averaging and the THD readout are configured separately.
    bool same(const SpectrumOptions &b) const {
        return window==b.window && scale==b.scale && channel==b.channel && removeDc==b.removeDc && fullRate==b.fullRate;
    }
};
struct SpectrumResult {
    unsigned count=0,bins=0,peakBin=0,decimation=1;
    double binHz=0,peakHz=0;
    float peakCodes=0,maximum=0;
    bool valid=false,hasPeak=false;
    uint32_t first=0; // First analyzed point in the record's chronological order.
    unsigned averaged=0; // Frames in the shown power mean (1 with FFT averages Off).
};
struct SpectrumStorage {
    // Exactly 2048 points: the one CMSIS-DSP real FFT length whose tables are linked.
    static constexpr unsigned Capacity=2048, MinimumCount=Capacity;
    // real: the windowed input (the FFT works in place on it), then this frame's magnitudes while they
    // join the mean; imaginary: the packed FFT output; amplitude: the shown magnitudes (their power mean).
    // weights: the window's first half. It is symmetric, and this storage takes its RAM from the stack.
    float real[Capacity],imaginary[Capacity],weights[Capacity/2],amplitude[Capacity/2+1];
    SpectrumResult result;
    unsigned windowCount=0;
    SpectrumWindow cachedWindow=SpectrumWindow::Rectangular;
    float weightSum=0;
    float windowBins[3][2]{}; // The window's transform at bins 0..2 (re, im): an offset's share of them.
    float lobe[2]{}; // Bins 1, 2 without the offset's share (SpectrumPeak::lobe), averaged as amplitude.
    float weight(unsigned i) const { return weights[i<(windowCount+1)/2 ? i : windowCount-1-i]; }
};
class Spectrum {
public:
    // continuing: the frame follows the shown result's in the same context, so it joins its mean
    // (options.averages); otherwise the mean restarts with it.
    static bool calculate(SpectrumStorage &,const FrameView &,const SpectrumOptions &,bool continuing=false);
    // The window's weights, their sum and its transform at bins 0..2, kept until count or type changes.
    // count: Capacity at most.
    static void window(SpectrumStorage &,unsigned count,SpectrumWindow);
private:
    static bool transform(SpectrumStorage &,unsigned);
};
} // namespace openosc::scope
