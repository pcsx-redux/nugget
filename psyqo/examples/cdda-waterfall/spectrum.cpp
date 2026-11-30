/*

MIT License

Copyright (c) 2026 PCSX-Redux authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

*/

#include "spectrum.hh"

#include "psyqo/trigonometry.hh"

namespace {

struct Complex {
    int32_t real;
    int32_t imag;
};

struct Twiddles {
    Complex values[Spectrum::SAMPLES / 2];

    Twiddles() {
        psyqo::Trig<15> trig;
        for (unsigned i = 0; i < Spectrum::SAMPLES / 2; i++) {
            psyqo::Angle angle(i * 2048 / Spectrum::SAMPLES, psyqo::Angle::RAW);
            values[i] = {trig.cos(angle).raw(), -trig.sin(angle).raw()};
        }
    }
};

static __attribute__((section(".scratchpad"))) const Twiddles twiddles;

uint32_t isqrt(uint32_t v) {
    uint32_t root = 0;
    uint32_t bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= root + bit) {
            v -= root + bit;
            root = (root >> 1) + bit;
        } else {
            root >>= 1;
        }
        bit >>= 2;
    }
    return root;
}

}  // namespace

void Spectrum::computeBands(std::span<const int16_t, SAMPLES> samples, std::span<uint16_t, BANDS> bands) {
    Complex bins[SAMPLES];
    unsigned reversed = 0;
    for (unsigned i = 0; i < SAMPLES; i++) {
        bins[reversed] = {samples[i], 0};
        unsigned bit = SAMPLES / 2;
        while (reversed & bit) {
            reversed ^= bit;
            bit >>= 1;
        }
        reversed ^= bit;
    }

    for (unsigned length = 2; length <= SAMPLES; length *= 2) {
        unsigned half = length / 2;
        for (unsigned start = 0; start < SAMPLES; start += length) {
            for (unsigned j = 0; j < half; j++) {
                Complex w = twiddles.values[j * SAMPLES / length];
                Complex odd = bins[start + j + half];
                int32_t real = (int64_t(odd.real) * w.real - int64_t(odd.imag) * w.imag + (1 << 14)) >> 15;
                int32_t imag = (int64_t(odd.real) * w.imag + int64_t(odd.imag) * w.real + (1 << 14)) >> 15;
                Complex even = bins[start + j];
                bins[start + j] = {even.real + real, even.imag + imag};
                bins[start + j + half] = {even.real - real, even.imag - imag};
            }
        }
    }

    for (unsigned band = 0; band < BANDS; band++) {
        uint32_t maxSquared = 0;
        bool saturated = false;
        for (unsigned k = BAND_EDGES[band]; k < BAND_EDGES[band + 1]; k++) {
            int32_t real = bins[k].real / int32_t(SAMPLES / 2);
            int32_t imag = bins[k].imag / int32_t(SAMPLES / 2);
            if (real >= 32767 || real <= -32767 || imag >= 32767 || imag <= -32767) {
                saturated = true;
                break;
            }
            uint32_t squared = uint32_t(real * real) + uint32_t(imag * imag);
            if (squared > maxSquared) maxSquared = squared;
        }
        uint32_t magnitude = saturated ? 32767 : isqrt(maxSquared);
        bands[band] = magnitude > 32767 ? 32767 : magnitude;
    }
}
