#include "openosc/acquisition/spectrum.hpp"
#include <cmath>

namespace openosc::scope {
namespace {
constexpr double Pi=3.14159265358979323846;
}
void Spectrum::window(SpectrumStorage &s,unsigned count,SpectrumWindow type) {
    if (s.windowCount==count && s.cachedWindow==type) return;
    s.windowCount=count; s.cachedWindow=type; s.weightSum=0;
    // The angle runs to 2 pi at the last sample, so sample count-1-i has the weight of sample i.
    for (unsigned i=0;i<(count+1)/2;++i) { // An odd count's middle sample too.
        const double angle=2*Pi*i/(count-1);
        s.weights[i]=type==SpectrumWindow::Rectangular ? 1 : type==SpectrumWindow::Hann ? .5-.5*std::cos(angle) :
            type==SpectrumWindow::Hamming ? .54-.46*std::cos(angle) : .42-.5*std::cos(angle)+.08*std::cos(2*angle);
    }
    for (unsigned i=0;i<count;++i) s.weightSum+=s.weight(i);
    for (unsigned k=0;k<3;++k) { // Rotating by e^(-2 pi i k/count) a sample.
        const double c=std::cos(2*Pi*k/count),d=-std::sin(2*Pi*k/count);
        double re=0,im=0,zr=1,zi=0;
        for (unsigned i=0;i<count;++i) {
            re+=s.weight(i)*zr; im+=s.weight(i)*zi;
            const double t=zr*c-zi*d; zi=zr*d+zi*c; zr=t;
        }
        s.windowBins[k][0]=float(re); s.windowBins[k][1]=float(im);
    }
}
} // namespace openosc::scope
