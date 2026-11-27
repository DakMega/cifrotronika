#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <array>
#include <complex>
#include <cstddef>
#include <cmath>

namespace tapedb
{

/**
 * @brief Zero-magnitude-distortion fractional interchannel delay filter for tape head azimuth modeling.
 *
 * Implements a 1st-order Thiran Allpass filter combined with an integer sample delay buffer:
 *   A(z) = (a + z^-1) / (1 + a * z^-1), where a = (1 - d) / (1 + d)
 *
 * Mathematical and acoustic invariants:
 * 1. Strictly flat unit magnitude |H(f)| == 1.0 (0.0000 dB ripple across 20 Hz to Nyquist).
 * 2. Symmetric delay split between channels: Left gets -Delta/2, Right gets +Delta/2.
 * 3. Base latency compensation: Adds common integer base delay to guarantee causality (delay >= 0)
 *    while preserving exact differential interchannel delay Delta = Delay_R - Delay_L.
 * 4. Zero phase distortion on monaural signals when azimuth_delay_us == 0 (bit-exact passthrough).
 * 5. Real-time safe: strictly 0 heap allocations in audio thread, hardware FTZ/DAZ subnormal protection,
 *    and NaN/Inf sanitization.
 */
class AzimuthAllpass
{
public:
    static constexpr int kMaxChannels = 8;
    static constexpr int kMaxDelaySamples = 64; // Max delay line depth (power of 2)
    static constexpr int kBufferMask = kMaxDelaySamples - 1; // 63

    AzimuthAllpass() noexcept;
    ~AzimuthAllpass() noexcept = default;

    AzimuthAllpass(const AzimuthAllpass&) = default;
    AzimuthAllpass& operator=(const AzimuthAllpass&) = default;
    AzimuthAllpass(AzimuthAllpass&&) noexcept = default;
    AzimuthAllpass& operator=(AzimuthAllpass&&) noexcept = default;

    /**
     * @brief Resets all circular delay lines and allpass filter state variables to zero.
     */
    void reset() noexcept;

    /**
     * @brief Prepares filter for operating sample rate and recomputes delay parameters.
     * @param sampleRate Host sample rate in Hz.
     */
    void prepare(double sampleRate) noexcept;

    /**
     * @brief Configures filter from a .tapedb package profile at specified sample rate.
     * @param package TapeDbPackage reference containing azimuth_delay_us.
     * @param sampleRate Host sample rate in Hz.
     */
    void configure(const TapeDbPackage& package, double sampleRate) noexcept;

    /**
     * @brief Sets interchannel azimuth delay in microseconds.
     * @param azimuthDelayUs Delay in microseconds (e.g. -0.72 us, -11.258 us).
     *        Positive values mean Right channel delayed relative to Left;
     *        Negative values mean Left channel delayed relative to Right.
     */
    void setAzimuthDelayUs(float azimuthDelayUs) noexcept;

    /**
     * @brief In-place stereo block processing (channel 0 = Left, channel 1 = Right).
     */
    void process(float* left, float* right, int numSamples, bool enabled = true) noexcept;

    /**
     * @brief In-place multi-channel block processing.
     */
    void process(float* const* channelData, int numChannels, int numSamples, bool enabled = true) noexcept;

    /**
     * @brief In-place block processing for a specific channel.
     */
    void processChannel(int channel, float* channelData, int numSamples) noexcept;

    /**
     * @brief Processes a single sample for a specific channel (0 = Left, 1 = Right).
     */
    [[nodiscard]] float processSample(int channel, float sample) noexcept;

    // Getters and inspection utilities
    [[nodiscard]] float getAzimuthDelayUs() const noexcept { return azimuthDelayUs_; }
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] float getInterchannelDelaySamples() const noexcept { return deltaSamples_; }
    [[nodiscard]] int getBaseDelaySamples() const noexcept { return baseDelaySamples_; }
    [[nodiscard]] bool isBypassed() const noexcept { return isBypassed_; }
    [[nodiscard]] float getChannelDelaySamples(int channel) const noexcept;
    [[nodiscard]] int getChannelIntegerDelay(int channel) const noexcept;
    [[nodiscard]] float getChannelFractionalDelay(int channel) const noexcept;
    [[nodiscard]] float getChannelAllpassCoeff(int channel) const noexcept;
    [[nodiscard]] bool isChannelAllpassActive(int channel) const noexcept;

    /**
     * @brief Evaluates complex frequency response H_ch(e^jw) for channel ch (0 or 1) at frequencyHz.
     */
    [[nodiscard]] std::complex<double> evaluateTransferFunction(int channel, double frequencyHz) const noexcept;

    /**
     * @brief Evaluates magnitude response in dB for channel ch (0 or 1) at frequencyHz.
     * Strictly 0.0000 dB across all frequencies.
     */
    [[nodiscard]] double getMagnitudeResponseDb(int channel, double frequencyHz) const noexcept;

    /**
     * @brief Evaluates phase in radians for channel ch (0 or 1) at frequencyHz.
     */
    [[nodiscard]] double getPhaseResponseRad(int channel, double frequencyHz) const noexcept;

    /**
     * @brief Evaluates analytical phase difference (Phase_R - Phase_L) in degrees at frequencyHz.
     */
    [[nodiscard]] double getPhaseDifferenceDeg(double frequencyHz) const noexcept;

private:
    void updateDelays() noexcept;

    static inline float sanitizeFloat(float val) noexcept
    {
        if (!std::isfinite(val) || std::abs(val) < 1.0e-30f)
        {
            return 0.0f;
        }
        return val;
    }

    struct ChannelFilter
    {
        std::array<float, kMaxDelaySamples> delayBuffer{};
        int writeIndex{0};
        int intDelay{0};
        float fracDelay{0.0f};
        float aCoeff{0.0f};
        float x1{0.0f};
        float y1{0.0f};
        bool useAllpass{false};
    };

    std::array<ChannelFilter, kMaxChannels> channels_{};
    float azimuthDelayUs_{0.0f};
    double sampleRate_{96000.0};
    float deltaSamples_{0.0f};
    int baseDelaySamples_{0};
    bool isBypassed_{true};
};

} // namespace tapedb
