#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <array>
#include <complex>
#include <cstddef>

namespace tapedb
{

/**
 * @brief Zero-latency parametric IIR biquad filter for analog tape head bump resonance.
 *
 * Implements Transposed Direct Form II (DF2T) topology with state variables s1, s2 per channel.
 * Dynamically calculates Robert Bristow-Johnson (RBJ) Audio EQ Cookbook peaking filter coefficients
 * based on center frequency (fc), quality factor (Q), and gain (gainDb) across host sample rates
 * from 44.1 kHz to 192 kHz with strict frequency and peak magnitude invariance (< 0.001 dB error).
 *
 * Real-time characteristics:
 * - Algorithmic latency: 0 samples
 * - Audio thread memory allocation: 0 bytes (100% allocation-free)
 * - Thread-safety: Member instances are intended for single processing thread execution.
 * - Numerical stability: FTZ/DAZ subnormal protection and NaN/Inf sanitization.
 */
class HeadBumpFilter
{
public:
    static constexpr int kMaxChannels = 8;

    /**
     * @brief Normalized second-order IIR biquad transfer function coefficients:
     * H(z) = (b0 + b1*z^-1 + b2*z^-2) / (1 + a1*z^-1 + a2*z^-2)
     */
    struct Coefficients
    {
        double b0{1.0};
        double b1{0.0};
        double b2{0.0};
        double a1{0.0};
        double a2{0.0};
    };

    /**
     * @brief Transposed Direct Form II state variables for a single channel.
     */
    struct ChannelState
    {
        float s1{0.0f};
        float s2{0.0f};
    };

    HeadBumpFilter() noexcept;
    ~HeadBumpFilter() noexcept = default;

    HeadBumpFilter(const HeadBumpFilter&) = default;
    HeadBumpFilter& operator=(const HeadBumpFilter&) = default;
    HeadBumpFilter(HeadBumpFilter&&) noexcept = default;
    HeadBumpFilter& operator=(HeadBumpFilter&&) noexcept = default;

    /**
     * @brief Clears all internal delay state variables (s1, s2) across all channels.
     */
    void reset() noexcept;

    /**
     * @brief Clears internal delay state variables for a specific channel.
     * @param channel Index of channel (0 to kMaxChannels - 1).
     */
    void resetChannel(int channel) noexcept;

    /**
     * @brief Updates operating sample rate and recalculates filter coefficients.
     * @param sampleRate Host audio sample rate in Hz (e.g. 44100, 48000, 96000, 192000).
     */
    void prepare(double sampleRate) noexcept;

    /**
     * @brief Configures filter from a .tapedb package HeadBumpSpec at specified sample rate.
     * @param spec Head bump specifications extracted from manifest.json.
     * @param sampleRate Host audio sample rate in Hz.
     */
    void configure(const HeadBumpSpec& spec, double sampleRate) noexcept;

    /**
     * @brief Configures filter parameters directly.
     * @param centerFrequencyHz Center resonance frequency in Hz (typically 30-250 Hz).
     * @param gainDb Peak boost/cut in dB (e.g. +0.5 to +3.5 dB).
     * @param qFactor Quality factor Q (typically 0.5 to 1.5).
     * @param sampleRate Host audio sample rate in Hz.
     * @param hasBump If false, filter is forced to pure transparent passthrough.
     */
    void setParameters(float centerFrequencyHz, float gainDb, float qFactor, double sampleRate, bool hasBump = true) noexcept;

    /**
     * @brief Manually forces filter into or out of transparent passthrough mode.
     */
    void setPassthrough(bool passthrough) noexcept;

    /**
     * @brief In-place audio block processing for a single channel (operates on channel 0).
     * Strictly allocation-free and zero latency.
     * @param channelData Pointer to contiguous float audio samples.
     * @param numSamples Number of samples to process.
     */
    void process(float* channelData, int numSamples) noexcept;

    /**
     * @brief In-place audio block processing for a stereo pair (channel 0 = left, channel 1 = right).
     * Strictly allocation-free and zero latency.
     * @param left Pointer to contiguous left channel audio samples.
     * @param right Pointer to contiguous right channel audio samples.
     * @param numSamples Number of samples to process.
     */
    void process(float* left, float* right, int numSamples) noexcept;

    /**
     * @brief In-place audio block processing for an arbitrary multi-channel buffer array.
     * Strictly allocation-free and zero latency.
     * @param channelData Array of pointers to channel buffers.
     * @param numChannels Number of channels in array (processed up to kMaxChannels).
     * @param numSamples Number of samples to process per channel.
     */
    void process(float* const* channelData, int numChannels, int numSamples) noexcept;

    /**
     * @brief In-place audio block processing for a specified channel index.
     * Strictly allocation-free and zero latency.
     * @param channel Channel index (0 to kMaxChannels - 1).
     * @param channelData Pointer to contiguous float audio samples.
     * @param numSamples Number of samples to process.
     */
    void processChannel(int channel, float* channelData, int numSamples) noexcept;

    /**
     * @brief Per-sample processing for a specified channel.
     * @param channel Channel index (0 to kMaxChannels - 1).
     * @param inputSample Input audio sample.
     * @return Filtered output sample.
     */
    [[nodiscard]] float processSample(int channel, float inputSample) noexcept;

    // Getters and inspection utilities
    [[nodiscard]] Coefficients getCoefficients() const noexcept { return coeffs_; }
    [[nodiscard]] double getB0() const noexcept { return coeffs_.b0; }
    [[nodiscard]] double getB1() const noexcept { return coeffs_.b1; }
    [[nodiscard]] double getB2() const noexcept { return coeffs_.b2; }
    [[nodiscard]] double getA1() const noexcept { return coeffs_.a1; }
    [[nodiscard]] double getA2() const noexcept { return coeffs_.a2; }
    [[nodiscard]] bool isPassthrough() const noexcept { return isPassthrough_; }
    [[nodiscard]] bool hasBump() const noexcept { return hasBump_; }
    [[nodiscard]] float getCenterFrequency() const noexcept { return centerFrequencyHz_; }
    [[nodiscard]] float getGainDb() const noexcept { return gainDb_; }
    [[nodiscard]] float getQ() const noexcept { return qFactor_; }
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }

    /**
     * @brief Returns current state variables for a given channel.
     */
    [[nodiscard]] ChannelState getState(int channel = 0) const noexcept;

    /**
     * @brief Computes exact analytical complex transfer function H(e^jw) at specified frequency.
     * @param frequencyHz Frequency in Hz to evaluate.
     * @return Complex transfer function value H(e^jw).
     */
    [[nodiscard]] std::complex<double> evaluateTransferFunction(double frequencyHz) const noexcept;

    /**
     * @brief Computes analytical magnitude response in dB at specified frequency.
     * @param frequencyHz Frequency in Hz to evaluate.
     * @return Magnitude response in dB (20 * log10(|H(e^jw)|)).
     */
    [[nodiscard]] double getMagnitudeResponseDb(double frequencyHz) const noexcept;

private:
    void setPassthroughInternal() noexcept;
    void recalculateCoefficients() noexcept;

    static inline float sanitizeState(float val) noexcept
    {
        // Flush subnormals (< 1e-30) and non-finite values (NaN / Inf) to zero
        if (!std::isfinite(val) || std::abs(val) < 1.0e-30f)
        {
            return 0.0f;
        }
        return val;
    }

    Coefficients coeffs_{};
    std::array<ChannelState, kMaxChannels> states_{};
    bool hasBump_{false};
    bool isPassthrough_{true};
    float centerFrequencyHz_{87.9f};
    float gainDb_{0.0f};
    float qFactor_{0.707f};
    double sampleRate_{96000.0};
};

} // namespace tapedb
