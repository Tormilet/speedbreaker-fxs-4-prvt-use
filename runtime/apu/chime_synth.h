// SpeedBreaker runtime. GPL-3.0-or-later (see COPYING).
//
// The achievement notification's chime, made here rather than kept as a
// recording (header only; tests/achievements_test.cpp). Its own sound, not
// the console's: a soft breath of filtered noise, then two rounded hits a
// fourth apart (D4 + A4, then G4 + D5 + G5) that fade within a second, high
// frequencies rolled off so it stays quiet and easy on the ear.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace apu::chime
{
    inline constexpr int kRate = 48000;
    inline constexpr double kSeconds = 1.7;
    inline constexpr float kPeak = 0.32f;  // of full scale, before the Master Volume

    // One pole low-pass with time constant `ms`.
    struct OnePole
    {
        double a, y = 0.0;
        explicit OnePole(double ms) : a(1.0 - std::exp(-1000.0 / (ms * kRate))) {}
        double operator()(double x) { return y += a * (x - y); }
    };

    // Interleaved stereo float at kRate: the right channel 12 ms behind the left.
    inline std::vector<float> Synthesize()
    {
        constexpr double kPi = 3.14159265358979323846;
        const int n = int(kSeconds * kRate);
        std::vector<double> mono(n);
        // Deterministic noise (xorshift), darkened and without its rumble.
        uint32_t state = 0x9E3779B9u;
        auto white = [&] {
            state ^= state << 13; state ^= state >> 17; state ^= state << 5;
            return double(state) / 2147483648.0 - 1.0;
        };
        OnePole dark(0.6), rumble(6.0), soft(0.15);
        struct Tone { double freq, amp, hit, decay; double phase = 0.0; };
        Tone tones[] = {
            { 293.66, 0.75, 0.24, 5.5 }, { 440.00, 0.45, 0.24, 6.0 },                              // first hit
            { 392.00, 0.80, 0.38, 3.8 }, { 587.33, 0.55, 0.38, 4.2 }, { 783.99, 0.15, 0.38, 5.5 },  // second
        };
        for (int i = 0; i < n; i++)
        {
            const double t = double(i) / kRate;
            const double d = dark(white());
            const double noise = d - rumble(d);
            const double rise = std::clamp(t / 0.24, 0.0, 1.0);
            const double breath = std::pow(rise, 2.5) * std::exp(-std::max(t - 0.24, 0.0) * 6.0);
            double x = 1.6 * noise * breath;
            for (Tone& tone : tones)
            {
                if (t < tone.hit)
                    continue;
                const double tt = t - tone.hit;
                const double f = tone.freq * (1.0 + 0.02 * (1.0 - std::exp(-tt * 30.0)));  // a slight lift into the note
                tone.phase += 2.0 * kPi * f / kRate;
                const double env = (1.0 - std::exp(-tt * 35.0)) * std::exp(-tt * tone.decay);
                x += tone.amp * env * (std::sin(tone.phase) + 0.06 * std::sin(2.0 * tone.phase));
            }
            mono[i] = soft(x);
        }
        double peak = 0.0;
        for (double v : mono)
            peak = std::max(peak, std::abs(v));
        const double gain = peak > 0.0 ? kPeak / peak : 0.0;
        // A fade over the last 50 ms, so it never ends on a click.
        const int fade = kRate / 20;
        const int delay = kRate * 12 / 1000;
        std::vector<float> out(size_t(n) * 2);
        for (int i = 0; i < n; i++)
        {
            const double tail = std::min(1.0, double(n - i) / fade);
            out[2 * size_t(i)] = float(mono[i] * gain * tail);
            out[2 * size_t(i) + 1] = i >= delay ? float(mono[i - delay] * gain * tail) : 0.0f;
        }
        return out;
    }
}
