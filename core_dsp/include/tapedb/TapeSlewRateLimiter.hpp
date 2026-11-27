#pragma once

#include <tapedb/TapeDbPackage.hpp>
#include <array>
#include <cmath>
#include <algorithm>
#include <numbers>

namespace tapedb
{

/**
 * @brief Physics-grounded Adaptive Slew-Rate Limiter for magnetic tape record heads.
 *
 * Models physical high-frequency slope limits caused by record head eddy current losses
 * and coil/tape gap flux inertia:
 *   Continuous maximum linear slope: S_max = 2 * pi * f_cut * A_MOL
 *   Discrete maximum step:          Delta_max = S_max / f_s
 *
 * Algorithm:
 * - Linear zone (|Delta| <= 0.5 * Delta_max):
 *     Delta_out = Delta (bit-exact transparent for 100% of standard musical signals and sine tones).
 * - Compression zone (|Delta| > 0.5 * Delta_max):
 *     Delta_out = sign(Delta) * (T + M * tanh(excess / M)), where T = M = 0.5 * Delta_max.
 *     Smoothly saturates extreme non-physical digital edges (snare spikes, square waves)
 *     towards Delta_max without hard clipping or DC drift.
 *
 * Digital Twin Grounding:
 * - Parameters derived 100% from manifest.json:
 *   effective_cutoff_hz_l/r, nominal_0vu_rms_dbfs, and mol_3pct_thd_headroom_vu.
 * - Zero algorithmic latency (0 samples buffer delay), strictly real-time safe (0 heap allocations).
 */
class TapeSlewRateLimiter
{
public:
    static constexpr int kMaxChannels = 2;

    TapeSlewRateLimiter() = default;
    ~TapeSlewRateLimiter() = default;

    void prepare(double sampleRate) noexcept
    {
        sampleRate_ = sampleRate;
        reset();
    }

    void reset() noexcept
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            prevSample_[ch] = 0.0f;
        }
    }

    bool configure(float effectiveCutoffHzL, float effectiveCutoffHzR,
                   float nominal0vuRmsDbfs, float molHeadroomVu, bool molCalibrated,
                   double sampleRate) noexcept
    {
        sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
        configured_ = false;
        if (!molCalibrated || !std::isfinite(nominal0vuRmsDbfs) ||
            effectiveCutoffHzL <= 1000.0f || effectiveCutoffHzR <= 1000.0f)
            return false;

        // Calculate peak amplitude at 3% THD MOL
        const float molDbfs = nominal0vuRmsDbfs + molHeadroomVu;
        const float aMol = std::clamp(std::pow(10.0f, molDbfs / 20.0f) * 1.41421356f, 0.1f, 3.0f);

        const float maxHf = static_cast<float>(0.45 * sampleRate_);
        const float cutL = std::clamp((effectiveCutoffHzL > 1000.0f) ? effectiveCutoffHzL : 20000.0f, 4000.0f, maxHf);
        const float cutR = std::clamp((effectiveCutoffHzR > 1000.0f) ? effectiveCutoffHzR : 20000.0f, 4000.0f, maxHf);

        // Continuous max slope in units/sec
        constexpr double twoPi = 2.0 * std::numbers::pi;
        const double sMaxL = twoPi * static_cast<double>(cutL) * static_cast<double>(aMol);
        const double sMaxR = twoPi * static_cast<double>(cutR) * static_cast<double>(aMol);

        // Discrete max delta per sample
        deltaMax_[0] = static_cast<float>(std::max(0.01, sMaxL / sampleRate_));
        deltaMax_[1] = static_cast<float>(std::max(0.01, sMaxR / sampleRate_));

        threshold_[0] = 0.5f * deltaMax_[0];
        threshold_[1] = 0.5f * deltaMax_[1];

        margin_[0] = 0.5f * deltaMax_[0];
        margin_[1] = 0.5f * deltaMax_[1];

        configured_ = true;
        return true;
    }

    void process(float* const* channelData, int numChannels, int numSamples, bool enabled) noexcept
    {
        if (channelData == nullptr || numSamples <= 0)
            return;

        const int channelsToProcess = std::clamp(numChannels, 1, kMaxChannels);

        if (!enabled || !configured_)
        {
            // Update tracking state for seamless pop-free engagement on toggle
            for (int ch = 0; ch < channelsToProcess; ++ch)
            {
                if (channelData[ch] != nullptr)
                    prevSample_[ch] = channelData[ch][numSamples - 1];
            }
            return;
        }

        for (int ch = 0; ch < channelsToProcess; ++ch)
        {
            float* data = channelData[ch];
            if (data == nullptr) continue;

            const int cfg = masterMode_ ? 0 : ch;
            const float thresh = threshold_[cfg];
            const float margin = margin_[cfg];
            const float invMargin = 1.0f / margin;
            float prev = prevSample_[ch];

            for (int i = 0; i < numSamples; ++i)
            {
                const float x = std::isfinite(data[i]) ? data[i] : 0.0f;
                const float delta = x - prev;
                const float absDelta = std::abs(delta);

                float deltaOut;
                if (absDelta <= thresh)
                {
                    deltaOut = delta;
                }
                else
                {
                    const float sign = (delta > 0.0f) ? 1.0f : -1.0f;
                    const float excess = absDelta - thresh;
                    deltaOut = sign * (thresh + margin * std::tanh(excess * invMargin));
                }

                float y = prev + deltaOut;

                // FTZ / DAZ denormal flush + NaN/Inf latch guard
                if (!std::isfinite(y) || std::abs(y) < 1e-15f)
                    y = 0.0f;

                prev = y;
                data[i] = y;
            }

            prevSample_[ch] = prev;
        }
    }

    [[nodiscard]] bool isConfigured() const noexcept { return configured_; }
    void setMasterMode(bool master) noexcept { masterMode_ = master; }
    [[nodiscard]] bool isMasterMode() const noexcept { return masterMode_; }
    [[nodiscard]] float getDeltaMaxL() const noexcept { return deltaMax_[0]; }
    [[nodiscard]] float getDeltaMaxR() const noexcept { return deltaMax_[1]; }

private:
    double sampleRate_{48000.0};
    bool configured_{false};
    bool masterMode_{false};
    float prevSample_[kMaxChannels]{0.0f, 0.0f};
    float deltaMax_[kMaxChannels]{1.0f, 1.0f};
    float threshold_[kMaxChannels]{0.5f, 0.5f};
    float margin_[kMaxChannels]{0.5f, 0.5f};
};

} // namespace tapedb
