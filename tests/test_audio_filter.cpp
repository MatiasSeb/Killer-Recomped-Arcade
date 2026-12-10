#include "test_main.h"
#include "audio_filter.h"
#include <cmath>
#include <vector>

// amplitud de salida (tras asentarse) para un seno de f Hz a fs
static double gain_at(double f, double fs) {
    LowPass lp; lp.set_rate(fs);
    double peak = 0;
    for (int i = 0; i < 20000; ++i) {
        float y = lp.process((float)std::sin(2 * 3.14159265358979 * f * i / fs));
        if (i > 10000) peak = std::max(peak, (double)std::fabs(y));
    }
    return peak;
}

TEST(lowpass_passes_low_cuts_high) {
    const double fs = 31250;
    CHECK(std::fabs(gain_at(200, fs) - 1.0) < 0.02);            // graves intactos
    CHECK(std::fabs(gain_at(1000, fs) - 1.0) < 0.03);
    CHECK(std::fabs(gain_at(LowPass::kCutoffHz, fs) - 0.7071) < 0.06);   // -3 dB en el corte
    CHECK(gain_at(14000, fs) < 0.45);                           // agudos cerca de Nyquist bajan
}

TEST(lowpass_dc_and_saturation) {
    LowPass lp; lp.set_rate(31250);
    std::vector<int16_t> s(4000, 32767);
    lp.process(s.data(), s.size());
    CHECK(s.back() >= 32700);                                   // continua: ganancia 1, sin desborde
    std::vector<int16_t> alt(4000);
    for (size_t i = 0; i < alt.size(); ++i) alt[i] = (int16_t)(i & 1 ? 32767 : -32768);
    LowPass l2; l2.set_rate(31250);
    l2.process(alt.data(), alt.size());
    CHECK(std::abs(alt.back()) < 6000);                         // Nyquist casi desaparece
}
