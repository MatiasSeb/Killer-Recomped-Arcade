// audio_filter.h — filtro opcional de salida (game.ini [audio] filter = 1): paso bajo de 2.º orden
// (Butterworth) que imita el filtro de reconstrucción y el amplificador del mueble. MAME no filtra
// (la DCS va directa al DAC): con filter = 0 el sonido es idéntico al de MAME.
#pragma once
#include <cstddef>
#include <cstdint>

class LowPass {
public:
    static constexpr double kCutoffHz = 9000.0;
    void set_rate(double fs);                     // recalcula los coeficientes (y no borra el estado)
    void reset() { z1_ = z2_ = 0; }
    float process(float x) {
        float y = b0_ * x + z1_;
        z1_ = b1_ * x - a1_ * y + z2_;
        z2_ = b2_ * x - a2_ * y;
        return y;
    }
    void process(int16_t* s, size_t n);           // en el sitio, con saturación a 16 bits
    double rate() const { return fs_; }
private:
    double fs_ = 0;
    float b0_ = 1, b1_ = 0, b2_ = 0, a1_ = 0, a2_ = 0, z1_ = 0, z2_ = 0;
};
