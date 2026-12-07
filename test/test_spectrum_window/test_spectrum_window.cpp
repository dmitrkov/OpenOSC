// The FFT's window (src/acquisition/spectrum_window.cpp): the weights of 2048 samples, their sum and
// the window's own transform at bins 0..2, against the textbook cosine sums in double precision.
#include "openosc/acquisition/spectrum.hpp"
#include <cmath>
#include <cstdio>
#include <unity.h>

using openosc::scope::Spectrum;
using openosc::scope::SpectrumStorage;
using openosc::scope::SpectrumWindow;

namespace {
constexpr unsigned Count=SpectrumStorage::Capacity;
constexpr double Pi=3.14159265358979323846;
const SpectrumWindow Windows[]={SpectrumWindow::Rectangular,SpectrumWindow::Hann,SpectrumWindow::Hamming,SpectrumWindow::Blackman};
const char *const Names[]={"Rectangular","Hann","Hamming","Blackman"};
// c0 - c1 cos(a) + c2 cos(2a), a = 2 pi i / (count - 1): the symmetric form, both ends on the window's edge.
constexpr double Coefficients[4][3]={{1,0,0},{.5,.5,0},{.54,.46,0},{.42,.5,.08}};
double reference(unsigned w,unsigned i) {
    const double a=2*Pi*i/(Count-1);
    return Coefficients[w][0]-Coefficients[w][1]*std::cos(a)+Coefficients[w][2]*std::cos(2*a);
}
SpectrumStorage storage;
const SpectrumStorage &made(unsigned w) {
    storage.windowCount=0; // Forget the cached window.
    Spectrum::window(storage,Count,Windows[w]);
    return storage;
}

// The storage shares DTCM with the stack, and a symmetric window needs half its weights kept.
void test_half_the_weights_are_stored() {
    TEST_ASSERT_EQUAL_UINT(Count/2*sizeof(float),sizeof(storage.weights));
}
void test_weights_follow_the_cosine_sums() {
    for (unsigned w=0;w<4;++w) {
        const auto &s=made(w);
        for (unsigned i=0;i<Count;++i) {
            char message[48];
            std::snprintf(message,sizeof message,"%s %u",Names[w],i);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1e-6f,float(reference(w,i)),s.weight(i),message);
        }
    }
}
void test_the_second_half_mirrors_the_first() {
    for (unsigned w=0;w<4;++w) {
        const auto &s=made(w);
        for (unsigned i=0;i<Count/2;++i) TEST_ASSERT_EQUAL_FLOAT_MESSAGE(s.weight(i),s.weight(Count-1-i),Names[w]);
    }
    // The ends and the middle of Hann: zero on both edges, one at the two middle samples within (pi/2047)^2/4.
    const auto &hann=made(1);
    TEST_ASSERT_EQUAL_FLOAT(0,hann.weight(0));
    TEST_ASSERT_EQUAL_FLOAT(0,hann.weight(Count-1));
    TEST_ASSERT_FLOAT_WITHIN(1e-6f,1,hann.weight(Count/2-1));
    TEST_ASSERT_FLOAT_WITHIN(1e-6f,1,hann.weight(Count/2));
}
// The cosines of 2047 steps around the circle sum to zero, and the last sample adds cos(2 pi) = 1 of
// each term: c0 count - c1 + c2 (the W(0) of spectrum_thd.cpp).
void test_weight_sum() {
    for (unsigned w=0;w<4;++w) {
        const double expected=Coefficients[w][0]*Count-Coefficients[w][1]+Coefficients[w][2];
        TEST_ASSERT_FLOAT_WITHIN_MESSAGE(.02f,float(expected),made(w).weightSum,Names[w]);
    }
    TEST_ASSERT_EQUAL_FLOAT(2048,made(0).weightSum);
    TEST_ASSERT_FLOAT_WITHIN(.02f,1023.5f,made(1).weightSum);
}
// sum w[i] e^(-2 pi i k/count) for k = 0..2, by the definition.
void test_window_bins() {
    for (unsigned w=0;w<4;++w) {
        const auto &s=made(w);
        for (unsigned k=0;k<3;++k) {
            double re=0,im=0;
            for (unsigned i=0;i<Count;++i) {
                const double a=2*Pi*k*i/Count;
                re+=reference(w,i)*std::cos(a); im-=reference(w,i)*std::sin(a);
            }
            char message[48];
            std::snprintf(message,sizeof message,"%s bin %u",Names[w],k);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1e-3f,float(re),s.windowBins[k][0],message);
            TEST_ASSERT_FLOAT_WITHIN_MESSAGE(1e-3f,float(im),s.windowBins[k][1],message);
        }
    }
}
// An odd count has a middle sample of its own: Hann's peak, exactly one.
void test_an_odd_count_keeps_its_middle_weight() {
    constexpr unsigned Odd=Count-1;
    storage.windowCount=0;
    for (auto &weight:storage.weights) weight=-1; // Nothing of an earlier window stands in for it.
    Spectrum::window(storage,Odd,SpectrumWindow::Hann);
    TEST_ASSERT_EQUAL_FLOAT(1,storage.weight(Odd/2));
    for (unsigned i=0;i<Odd;++i) {
        const double a=2*Pi*i/(Odd-1);
        TEST_ASSERT_FLOAT_WITHIN(1e-6f,float(.5-.5*std::cos(a)),storage.weight(i));
    }
    TEST_ASSERT_FLOAT_WITHIN(.02f,.5f*Odd-.5f,storage.weightSum); // c0 count - c1.
}
void test_the_window_is_kept_until_it_changes() {
    made(1);
    storage.weightSum=7; // A mark the same window leaves alone.
    Spectrum::window(storage,Count,SpectrumWindow::Hann);
    TEST_ASSERT_EQUAL_FLOAT(7,storage.weightSum);
    Spectrum::window(storage,Count,SpectrumWindow::Blackman);
    TEST_ASSERT_FLOAT_WITHIN(.02f,859.74f,storage.weightSum); // .42 * 2048 - .5 + .08.
    TEST_ASSERT_FLOAT_WITHIN(1e-6f,float(reference(3,700)),storage.weight(700));
}
}

void setUp() {}
void tearDown() {}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_half_the_weights_are_stored);
    RUN_TEST(test_weights_follow_the_cosine_sums);
    RUN_TEST(test_the_second_half_mirrors_the_first);
    RUN_TEST(test_weight_sum);
    RUN_TEST(test_window_bins);
    RUN_TEST(test_an_odd_count_keeps_its_middle_weight);
    RUN_TEST(test_the_window_is_kept_until_it_changes);
    return UNITY_END();
}
