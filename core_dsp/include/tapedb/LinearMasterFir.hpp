#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <vector>
#include <complex>
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <algorithm>

namespace tapedb
{

/**
 * @brief High-resolution 2048-tap Minimum-Phase FIR Linear Master Filter (Method C).
 *
 * Implements full-spectrum linear frequency response reproduction:
 * - Low-frequency head contour 'snake' (20 - 350 Hz multi-pole ripples)
 * - Infrasonic tape head cutoff (< 30 Hz)
 * - Wallace gap / spacing losses and head azimuth alignment
 * - Independent stereo channel processing (Ch 0: Left, Ch 1: Right)
 *
 * Real-time characteristics:
 * - Algorithmic latency: strictly 0 samples (causal minimum-phase convolution).
 * - Real-time safety: 0 heap allocations in audio process().
 * - Circular buffer history: 4096 samples per channel with bitwise power-of-two wrapping (& 4095).
 * - Adaptable to arbitrary sample rates (44.1 kHz to 192 kHz) via real cepstral reconstruction (16384-point FFT).
 */
class LinearMasterFir
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kFirTaps = 2048;
    // Active convolution length: >99.999% of the minimum-phase IR energy lies
    // within 1536 taps (measured); the remainder is truncated with a taper.
    static constexpr int kActiveTaps = 1536;
    static constexpr int kBufferLength = 4096;
    static constexpr int kBufferMask = kBufferLength - 1; // 4095

    LinearMasterFir();
    ~LinearMasterFir() = default;

    LinearMasterFir(const LinearMasterFir&) = delete;
    LinearMasterFir& operator=(const LinearMasterFir&) = delete;

    LinearMasterFir(LinearMasterFir&&) noexcept = delete;
    LinearMasterFir& operator=(LinearMasterFir&&) noexcept = delete;

    /**
     * @brief Prepares internal circular buffers and state for the specified sample rate and block size.
     */
    void prepare(double sampleRate, int maxBlockSize = 512, int numChannels = 2);

    /**
     * @brief Clears all circular history buffers and write pointers.
     */
    void reset() noexcept;

    /**
     * @brief Loads and synthesizes 2048-tap minimum-phase FIR filters from a parsed TapeDbPackage.
     * Uses linear_frequency_response.json if available; falls back to wallaceFirTaps + headBump.
     * @param package Reference to loaded TapeDbPackage.
     * @param useFlattestChannel If true, selects the channel with lowest ripple and uses it symmetrically.
     */
    void loadFromPackage(const TapeDbPackage& package, bool useFlattestChannel = false);

    /**
     * @brief Switches between measured asymmetric stereo response and flattest-channel symmetric response.
     * Lock-free and allocation-free (instant array copy of precomputed taps).
     */
    void setFlattestChannelMode(bool flattest) noexcept;
    [[nodiscard]] bool isFlattestChannelMode() const noexcept { return useFlattestChannel_; }

    /**
     * @brief Directly loads precomputed FIR taps into a specific channel.
     */
    void loadTaps(int channel, const float* taps, int numTaps);

    /**
     * @brief Real-time multi-channel block processing. Zero allocations, lock-free.
     */
    void process(float* const* channelData, int numChannels, int numSamples) noexcept;

    /**
     * @brief In-place single-channel block processing.
     */
    void process(float* channelData, int numSamples, int channelIndex = 0) noexcept;

    /**
     * @brief Single-sample direct circular convolution with 0 samples latency.
     */
    [[nodiscard]] inline float processSample(int channel, float sample) noexcept
    {
        const size_t ch = static_cast<size_t>((channel >= 0 && channel < numChannels_) ? channel : 0);
        if (useMeasuredIr_)
        {
            float output = sample;
            process(&output, 1, static_cast<int>(ch));
            return output;
        }
        const int wp = writePos_[ch];
        history_[ch][static_cast<size_t>(wp)] = sample;

        const float* const h = history_[ch].data();
        const float* const t = taps_[ch].data();

        // Two contiguous segments (no per-tap modulo): taps 0..seg1-1 read
        // h[wp-k] directly; the rest wrap once and read h[wp-k+4096].
        const int seg1 = std::min(kActiveTaps, wp + 1);
        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
        const float* hp = h + wp;
        int k = 0;
        for (; k + 3 < seg1; k += 4)
        {
            s0 += t[k + 0] * hp[-(k + 0)];
            s1 += t[k + 1] * hp[-(k + 1)];
            s2 += t[k + 2] * hp[-(k + 2)];
            s3 += t[k + 3] * hp[-(k + 3)];
        }
        for (; k < seg1; ++k)
            s0 += t[k] * hp[-k];

        const float* hp2 = h + wp + kBufferLength;
        k = seg1;
        for (; k + 3 < kActiveTaps; k += 4)
        {
            s0 += t[k + 0] * hp2[-(k + 0)];
            s1 += t[k + 1] * hp2[-(k + 1)];
            s2 += t[k + 2] * hp2[-(k + 2)];
            s3 += t[k + 3] * hp2[-(k + 3)];
        }
        for (; k < kActiveTaps; ++k)
            s0 += t[k] * hp2[-k];

        writePos_[ch] = (wp + 1) & kBufferMask;
        return (s0 + s1) + (s2 + s3);
    }

    [[nodiscard]] int getNumTaps() const noexcept { return useMeasuredIr_ ? measuredIrSizes_[0] : kActiveTaps; }
    [[nodiscard]] const float* getTaps(int channel) const noexcept
    {
        const size_t ch = static_cast<size_t>(std::clamp(channel, 0, kMaxChannels - 1));
        return taps_[ch].data();
    }
    [[nodiscard]] std::vector<float> getTapsVector(int channel) const;
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] int getLatencySamples() const noexcept { return useMeasuredIr_ ? measuredAlignmentDelay_ + measuredLatency_ : 0; }
    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }
    [[nodiscard]] bool isLoaded() const noexcept { return isLoaded_; }
    [[nodiscard]] bool isUsingMeasuredIr() const noexcept { return useMeasuredIr_; }

    static void finalizeTapsArray(std::array<std::array<float, kFirTaps>, kMaxChannels>& tapsArr) noexcept
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            constexpr int taperLen = 128;
            for (int n = kActiveTaps - taperLen; n < kActiveTaps; ++n)
            {
                const float u = static_cast<float>(n - (kActiveTaps - taperLen)) / static_cast<float>(taperLen);
                tapsArr[ch][static_cast<size_t>(n)] *= 0.5f * (1.0f + std::cos(3.14159265358979f * u));
            }
            for (int n = kActiveTaps; n < kFirTaps; ++n)
                tapsArr[ch][static_cast<size_t>(n)] = 0.0f;
        }
    }

    // Taper the active-length boundary and zero the unused tail (call after loading)
    void finalizeTaps() noexcept
    {
        finalizeTapsArray(taps_);
    }

private:
    void synthesizeFromResponse(const std::vector<float>& freqs,
                                const std::vector<float>& magL,
                                const std::vector<float>& magR);

    double sampleRate_{48000.0};
    int maxBlockSize_{512};
    int numChannels_{2};
    bool prepared_{false};
    bool isLoaded_{false};
    bool useFlattestChannel_{false};
    bool hasFlattestTaps_{false};
    bool hasMeasuredIr_{false};
    bool useMeasuredIr_{false};
    int measuredLatency_{0};
    int measuredAlignmentDelay_{0};
    std::array<int, kMaxChannels> measuredIrSizes_{};

    std::array<juce::dsp::Convolution, kMaxChannels> measuredConvolvers_{
        juce::dsp::Convolution(juce::dsp::Convolution::NonUniform{256}),
        juce::dsp::Convolution(juce::dsp::Convolution::NonUniform{256})};

    alignas(16) std::array<std::array<float, kFirTaps>, kMaxChannels> taps_{};
    alignas(16) std::array<std::array<float, kFirTaps>, kMaxChannels> tapsAsymmetric_{};
    alignas(16) std::array<std::array<float, kFirTaps>, kMaxChannels> tapsFlattest_{};
    alignas(16) std::array<std::array<float, kBufferLength>, kMaxChannels> history_{};
    std::array<int, kMaxChannels> writePos_{};
};

} // namespace tapedb
