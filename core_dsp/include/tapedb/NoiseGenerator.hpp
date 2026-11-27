#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <algorithm>
#include <vector>

namespace tapedb
{

/**
 * @brief Dual-source real-time spectral noise synthesizer for analog tape digital twin.
 *
 * Synthesizes calibrated tape bias hiss and preamp electronics noise floors matching
 * 2048-bin Power Spectral Density (PSD) vectors extracted during hardware metrology.
 *
 * Core subsystems:
 * 1. Fast xorshift128 PRNG:
 *    Generates deterministic, high-entropy, zero-mean, unit-variance white noise streams
 *    across independent audio channels without runtime heap allocations.
 * 2. Real-Time Spectral Shaping:
 *    Designs 192-tap FIR impulse responses from 2048-bin PSD profiles via inverse DFT
 *    with Hann windowing and unit L2-energy normalization (sum(h^2) == 1.0).
 * 3. Exact Metrological RMS Calibration:
 *    Scales shaped noise output to match preset calibration targets in dBFS
 *    (tape_rms_dbfs_l/r and electronics_rms_dbfs_l/r from manifest.json).
 *
 * Real-time characteristics:
 * - Algorithmic latency: 0 samples
 * - Audio thread memory allocation: 0 bytes (100% allocation-free)
 * - Thread-safety: Member instances are intended for single processing thread execution.
 * - Hardware FTZ/DAZ denormal protection.
 */
class NoiseGenerator
{
public:
    static constexpr int kMaxChannels = 8;
    static constexpr int kFirTaps = 192;
    static constexpr int kHistorySize = 256;
    static constexpr int kHistoryMask = kHistorySize - 1;
    static constexpr int kPsdBins = 2048;

    NoiseGenerator() noexcept;
    ~NoiseGenerator() noexcept = default;

    NoiseGenerator(const NoiseGenerator&) = default;
    NoiseGenerator& operator=(const NoiseGenerator&) = default;
    NoiseGenerator(NoiseGenerator&&) noexcept = default;
    NoiseGenerator& operator=(NoiseGenerator&&) noexcept = default;

    /**
     * @brief Resets PRNG states to deterministic seed and clears circular delay buffers.
     */
    void reset() noexcept;

    /**
     * @brief Prepares generator for host operating sample rate, max block size, and channel count.
     */
    void prepare(double sampleRate, int maxBlockSize = 512, int numChannels = 2) noexcept;

    /**
     * @brief Configures spectral filters and target RMS levels from .tapedb package.
     * @param package Loaded TapeDbPackage containing NoiseSpec vectors and CalibrationLevels.
     * @param sampleRate Host operating sample rate in Hz.
     */
    void configure(const TapeDbPackage& package, double sampleRate) noexcept;

    /**
     * @brief Configures spectral filters and target RMS levels directly from NoiseSpec.
     */
    void configure(const NoiseSpec& spec, double sampleRate, double operatingSampleRateHz = 96000.0) noexcept;

    /**
     * @brief Loads noise configuration directly from loaded package.
     */
    void loadFromPackage(const TapeDbPackage& package) noexcept
    {
        configure(package, sampleRate_);
    }

    /**
     * @brief Enables or disables tape bias hiss generation.
     */
    void setHissEnabled(bool enabled) noexcept { hissEnabled_ = enabled; }
    [[nodiscard]] bool isHissEnabled() const noexcept { return hissEnabled_; }

    /**
     * @brief Enables or disables electronics preamp floor generation.
     */
    void setElectronicsEnabled(bool enabled) noexcept { electronicsEnabled_ = enabled; }
    [[nodiscard]] bool isElectronicsEnabled() const noexcept { return electronicsEnabled_; }

    /**
     * @brief Adjusts fine trim gain for tape hiss in dB (default: 0.0 dB).
     */
    void setHissTrimDb(float trimDb) noexcept;
    [[nodiscard]] float getHissTrimDb() const noexcept { return hissTrimDb_; }

    /**
     * @brief Adjusts fine trim gain for electronics floor in dB (default: 0.0 dB).
     */
    void setElectronicsTrimDb(float trimDb) noexcept;
    [[nodiscard]] float getElectronicsTrimDb() const noexcept { return electronicsTrimDb_; }

    /**
     * @brief Sets master noise level multiplier (0.0 = off, 1.0 = calibrated nominal, 2.0 = +6 dB).
     */
    void setLevelMultiplier(float mult) noexcept { levelMultiplier_ = std::clamp(mult, 0.0f, 4.0f); }
    [[nodiscard]] float getLevelMultiplier() const noexcept { return levelMultiplier_; }

    /**
     * @brief In-place stereo block processing: adds calibrated noise to audio buffer.
     */
    void processAdd(float* left, float* right, int numSamples) noexcept;

    /**
     * @brief In-place multi-channel block processing: adds calibrated noise to buffer array.
     */
    void processAdd(float* const* channelData, int numChannels, int numSamples) noexcept;

    void processAddHiss(float* const* channelData, int numChannels, int numSamples) noexcept;
    void processAddElectronics(float* const* channelData, int numChannels, int numSamples) noexcept;

    void processAddHissChannel(int channel, float* channelData, int numSamples) noexcept;
    void processAddElectronicsChannel(int channel, float* channelData, int numSamples) noexcept;

    /**
     * @brief In-place block processing for a specific channel.
     */
    void processAddChannel(int channel, float* channelData, int numSamples) noexcept;

    /**
     * @brief Generates next isolated noise sample for a specific channel (hiss + electronics).
     */
    [[nodiscard]] float generateSample(int channel) noexcept;

    // Inspection getters
    [[nodiscard]] float getTapeRmsLinear(int channel = 0) const noexcept;
    [[nodiscard]] float getElectronicsRmsLinear(int channel = 0) const noexcept;
    [[nodiscard]] const std::array<float, kFirTaps>& getHissFirTaps(int channel = 0) const noexcept { return hissFirTaps_[static_cast<size_t>(channel)]; }
    [[nodiscard]] const std::array<float, kFirTaps>& getElecFirTaps(int channel = 0) const noexcept { return elecFirTaps_[static_cast<size_t>(channel)]; }
    [[nodiscard]] bool isConfigured() const noexcept { return isConfigured_; }

private:
    void designFirFromPsd(const std::vector<float>& psdVector, std::array<float, kFirTaps>& outTaps, double operatingSampleRateHz) noexcept;
    [[nodiscard]] float generateSourceSample(int channel, bool hiss) noexcept;

    // Fast xorshift128 algorithm generating zero-mean white noise with unit variance
    inline float nextWhiteNoise(int channel) noexcept
    {
        const size_t idx = static_cast<size_t>(channel & (kMaxChannels - 1));
        auto& s = prngState_[idx];
        uint32_t a = s[0];
        uint32_t b = s[1];
        uint32_t c = s[2];
        uint32_t d = s[3];
        if ((a | b | c | d) == 0u)
        {
            a = 0x12345678u + static_cast<uint32_t>(idx) * 0x9E3779B9u;
            b = 0x9ABCDEF0u ^ a;
            c = 0x0FEDCBA9u;
            d = 0x87654321u;
        }

        const uint32_t t = a ^ (a << 11);
        a = b;
        b = c;
        c = d;
        d = c ^ (((int32_t)c >> 11 ^ t) >> 8) ^ t;

        s[0] = a;
        s[1] = b;
        s[2] = c;
        s[3] = d;

        // Map signed int32 to uniform float [-1.0, 1.0] and scale by sqrt(3.0) for unit variance (sigma = 1.0)
        constexpr float kUniformToUnitVariance = 4.6566129e-10f * 1.7320508f;
        return static_cast<float>(static_cast<int32_t>(d)) * kUniformToUnitVariance;
    }

    static inline float flushDenormal(float val) noexcept
    {
        if (!std::isfinite(val) || std::abs(val) < 1.0e-30f)
        {
            return 0.0f;
        }
        return val;
    }

    // 192-tap FIR coefficients in 256-sample circular histories per channel
    std::array<std::array<float, kHistorySize>, kMaxChannels> historyHiss_{};
    std::array<std::array<float, kHistorySize>, kMaxChannels> historyElec_{};
    std::array<int, kMaxChannels> historyIdxHiss_{};
    std::array<int, kMaxChannels> historyIdxElec_{};

    // 192-tap unit-energy FIR coefficients per channel
    std::array<std::array<float, kFirTaps>, kMaxChannels> hissFirTaps_{};
    std::array<std::array<float, kFirTaps>, kMaxChannels> elecFirTaps_{};

    // xorshift128 state per channel (initialized with distinct coprime seeds)
    std::array<std::array<uint32_t, 4>, kMaxChannels> prngState_{};

    // Calibrated target linear RMS levels per channel
    std::array<float, kMaxChannels> tapeRmsLinear_{};
    std::array<float, kMaxChannels> elecRmsLinear_{};

    float hissTrimDb_{0.0f};
    float hissTrimLinear_{1.0f};
    float electronicsTrimDb_{0.0f};
    float electronicsTrimLinear_{1.0f};
    float levelMultiplier_{1.0f};
    double sampleRate_{96000.0};

    bool hissEnabled_{true};
    bool electronicsEnabled_{true};
    bool isConfigured_{false};
};

} // namespace tapedb
