#pragma once

#include <tapedb/TapeDbPackage.hpp>
#include <array>
#include <cmath>
#include <algorithm>
#include <numbers>

namespace tapedb
{

/**
 * @brief All-Pass Phase Dispersion Filter for analog tape recording simulation.
 *
 * Implements a 2-stage cascaded Direct Form II Transposed 2nd-order Allpass Filter (Biquad):
 *   H(z) = (b0 + b1*z^-1 + z^-2) / (1 + b1*z^-1 + b0*z^-2)
 *
 * Physical & Mathematical Invariants:
 * 1. Magnitude response is strictly identically 1.0 (0.00 dB) across all frequencies:
 *    zero amplitude alteration, pure phase dispersion.
 * 2. Stage 1 (LF Dispersion): Models the complex magnetic pole-piece group delay at the head bump.
 *    Derived directly from manifest.json: head_bump_biquad (center_frequency_hz, q_factor).
 * 3. Stage 2 (HF Dispersion): Models record head coil inductance and gap loss phase dispersion.
 *    Derived directly from manifest.json: effective_cutoff_hz_l/r (0.85 * fc, Q = 0.60).
 * 4. Disperses the coherent phase alignment of sharp transient harmonics, naturally reducing
 *    the crest factor before non-linear magnetic saturation (allowing denser, warmer tape drive).
 * 5. Zero algorithmic latency (0 samples buffer delay), strictly real-time safe (0 heap allocations).
 */
class TapeDispersionFilter
{
public:
    static constexpr int kMaxChannels = 2;

    struct BiquadAllpass
    {
        double b0{1.0};
        double b1{0.0};
        double b2{1.0};
        double a1{0.0};
        double a2{1.0};
        double s1[kMaxChannels]{0.0, 0.0};
        double s2[kMaxChannels]{0.0, 0.0};
        float freqHz{100.0f};
        float qFactor{0.7f};
        bool active{false};

        void reset() noexcept
        {
            for (int ch = 0; ch < kMaxChannels; ++ch)
            {
                s1[ch] = 0.0;
                s2[ch] = 0.0;
            }
        }

        void configure(float frequencyHz, float q, double sampleRate) noexcept
        {
            if (sampleRate <= 0.0 || frequencyHz <= 10.0f)
            {
                b0 = 1.0; b1 = 0.0; b2 = 1.0;
                a1 = 0.0; a2 = 1.0;
                active = false;
                reset();
                return;
            }

            const double nyquist = 0.5 * sampleRate;
            const double fc = std::clamp(static_cast<double>(frequencyHz), 10.0, nyquist * 0.95);
            const double qClamped = std::clamp(static_cast<double>(q), 0.1, 10.0);

            freqHz = static_cast<float>(fc);
            qFactor = static_cast<float>(qClamped);

            const double w0 = 2.0 * std::numbers::pi * fc / sampleRate;
            const double alpha = std::sin(w0) / (2.0 * qClamped);
            const double cosW0 = std::cos(w0);
            const double a0 = 1.0 + alpha;

            // Normalized allpass biquad coefficients
            b0 = (1.0 - alpha) / a0;
            b1 = (-2.0 * cosW0) / a0;
            b2 = 1.0;
            a1 = b1;
            a2 = b0;

            active = true;
            reset();
        }

        inline float processSample(int ch, float x) noexcept
        {
            if (!active) return x;
            const double xd = static_cast<double>(x);
            const double y = b0 * xd + s1[ch];
            s1[ch] = b1 * xd - a1 * y + s2[ch];
            s2[ch] = b2 * xd - a2 * y;

            // Denormal protection
            if (std::abs(s1[ch]) < 1e-25) s1[ch] = 0.0;
            if (std::abs(s2[ch]) < 1e-25) s2[ch] = 0.0;

            return static_cast<float>(y);
        }
    };

    TapeDispersionFilter() = default;
    ~TapeDispersionFilter() = default;

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = sampleRate;
        reset();
    }

    void reset() noexcept
    {
        lfAllpass_.reset();
        hfAllpass_[0].reset();
        hfAllpass_[1].reset();
    }

    bool configure(const HeadBumpSpec& headBump, float effectiveCutoffHzL, float effectiveCutoffHzR, double sampleRate) noexcept
    {
        sampleRate_ = sampleRate;
        lfAllpass_.reset();
        hfAllpass_[0].reset();
        hfAllpass_[1].reset();
        configured_ = false;

        if (headBump.hasBump && headBump.centerFrequencyHz >= 20.0f)
        {
            lfAllpass_.configure(std::clamp(headBump.centerFrequencyHz, 20.0f, 350.0f),
                                 std::clamp(headBump.qFactor, 0.20f, 3.0f), sampleRate_);
            configured_ = configured_ || lfAllpass_.active;
        }

        const float maxHf = static_cast<float>(0.45 * sampleRate_);
        if (effectiveCutoffHzL > 1000.0f)
        {
            hfAllpass_[0].configure(std::clamp(0.85f * effectiveCutoffHzL, 4000.0f, maxHf), 0.60f, sampleRate_);
            configured_ = configured_ || hfAllpass_[0].active;
        }
        if (effectiveCutoffHzR > 1000.0f)
        {
            hfAllpass_[1].configure(std::clamp(0.85f * effectiveCutoffHzR, 4000.0f, maxHf), 0.60f, sampleRate_);
            configured_ = configured_ || hfAllpass_[1].active;
        }
        return configured_;
    }

    void process(float* const* channelData, int numChannels, int numSamples, bool enabled) noexcept
    {
        if (!enabled || !configured_ || channelData == nullptr || numSamples <= 0)
            return;

        const int channelsToProcess = std::clamp(numChannels, 1, kMaxChannels);
        for (int ch = 0; ch < channelsToProcess; ++ch)
        {
            float* data = channelData[ch];
            if (data == nullptr) continue;

            auto& hf = hfAllpass_[static_cast<size_t>(ch)];
            for (int i = 0; i < numSamples; ++i)
            {
                float s = data[i];
                s = lfAllpass_.processSample(ch, s);
                s = hf.processSample(ch, s);
                data[i] = s;
            }
        }
    }

    [[nodiscard]] bool isConfigured() const noexcept { return configured_; }
    [[nodiscard]] float getLfFreq() const noexcept { return lfAllpass_.freqHz; }
    [[nodiscard]] float getHfFreqL() const noexcept { return hfAllpass_[0].freqHz; }
    [[nodiscard]] float getHfFreqR() const noexcept { return hfAllpass_[1].freqHz; }

private:
    double sampleRate_{48000.0};
    bool configured_{false};
    BiquadAllpass lfAllpass_;
    BiquadAllpass hfAllpass_[kMaxChannels];
};

} // namespace tapedb
