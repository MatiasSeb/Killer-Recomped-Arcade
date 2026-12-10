#include "audio_filter.h"
#include <algorithm>
#include <cmath>

void LowPass::set_rate(double fs) {
    fs_ = fs;
    if (fs <= 0) { b0_ = 1; b1_ = b2_ = a1_ = a2_ = 0; return; }
    // RBJ (Audio EQ Cookbook), Q = 1/sqrt(2)
    const double fc = std::min(kCutoffHz, fs * 0.45);
    const double w = 2 * 3.14159265358979323846 * fc / fs, c = std::cos(w), al = std::sin(w) / (2 * 0.7071067811865476);
    const double a0 = 1 + al;
    b0_ = (float)((1 - c) / 2 / a0);
    b1_ = (float)((1 - c) / a0);
    b2_ = b0_;
    a1_ = (float)(-2 * c / a0);
    a2_ = (float)((1 - al) / a0);
}

void LowPass::process(int16_t* s, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        float y = process((float)s[i]);
        s[i] = (int16_t)std::clamp(std::lround(y), -32768L, 32767L);
    }
}
