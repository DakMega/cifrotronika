#pragma once

#include <tapedb/FtzDaz.hpp>

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <numbers>

namespace tapedb
{

/**
 * @brief Real-time Total Harmonic Distortion (THD) estimator.
 *
 * Uses time-aligned cross-spectral coherence (`P_dist(w) = S_yy(w) - |S_xy(w)|^2 / S_xx(w)`)
 * over a 512-point Hann-windowed overlap-add STFT (128-sample hop). Linear frequency
 * responses, group delay differences, and existing musical overtones remain coherent with
 * the clean input and cancel out, while saturation-generated harmonics and intermodulation
 * distortion are isolated accurately across arbitrary music and single-tone signals.
 *
 * Guarantees:
 * - Real-time safe: strictly 0 heap allocations, 0 locks.
 * - Silence squelch gate: strictly returns 0.0% THD when carrier level is below -80 dBFS (< 1.0e-4).
 * - Normalized THD percentage in range [0.0%, 100.0%].
 */
class ThdEstimator
{
public:
    static constexpr float kSmallSignalGainG0 = 1.0f;
    static constexpr float kSquelchThreshold = 1.0e-4f;     // -80 dBFS reference for offline Goertzel tone analysis
    static constexpr float kDenormalThreshold = 1.0e-30f;
    static constexpr double kDefaultTauSeconds = 0.0417791;  // 41.78 ms ballistics
    static constexpr int kCohFftOrder = 9;
    static constexpr int kCohFftSize = 1 << kCohFftOrder;     // 512
    static constexpr int kCohHopSize = 128;                  // 75% overlap
    static constexpr int kCohBins = kCohFftSize / 2 + 1;     // 257
    static constexpr int kCohFrames = 4;                     // Finite sliding Welch window (4 hops, 0 stale memory)
    static constexpr double kReferenceFloorRms = 3.0e-4;     // Smooth -70.5 dBFS Wiener coherence floor (no hard gate)

    ThdEstimator() noexcept;
    ~ThdEstimator() noexcept = default;

    ThdEstimator(const ThdEstimator&) = delete;
    ThdEstimator& operator=(const ThdEstimator&) = delete;
    ThdEstimator(ThdEstimator&&) noexcept = delete;
    ThdEstimator& operator=(ThdEstimator&&) noexcept = delete;

    /**
     * @brief Prepares estimator for operating host sample rate.
     */
    void prepare(double sampleRate) noexcept;

    /**
     * @brief Resets all internal energy envelopes and state variables to zero.
     */
    void reset() noexcept;

    /**
     * @brief Resets spectral cross-covariance accumulators on nonlinear path switches.
     */
    void resetProjection() noexcept;

    /**
     * @brief Real-time block processing of time-aligned clean and saturated audio.
     * @param cleanInL Pointer to latency-aligned clean input signal (Left channel).
     * @param cleanInR Pointer to latency-aligned clean input signal (Right channel, nullable for mono).
     * @param satOutL Pointer to saturated output signal (Left channel).
     * @param satOutR Pointer to saturated output signal (Right channel, nullable for mono).
     * @param numSamples Number of samples in block.
     */
    void process(const float* cleanInL, const float* cleanInR,
                 const float* satOutL, const float* satOutR,
                 int numSamples) noexcept;

    /**
     * @brief Per-sample processing update.
     */
    void processSample(float cleanInL, float cleanInR,
                       float satOutL, float satOutR) noexcept;

    /**
     * @brief Returns current smoothed THD percentage [0.0%, 100.0%] for Left channel.
     * Enforces -80 dBFS silence squelch gate.
     */
    [[nodiscard]] float getThdPercentL() const noexcept;

    /**
     * @brief Returns current smoothed THD percentage [0.0%, 100.0%] for Right channel.
     * Enforces -80 dBFS silence squelch gate.
     */
    [[nodiscard]] float getThdPercentR() const noexcept;

    /**
     * @brief Returns maximum THD percentage across active channels.
     */
    [[nodiscard]] float getThdPercent() const noexcept;

    /**
     * @brief Analytical single-tone THD estimator using Goertzel fundamental extraction.
     * Designed for automated test suites, tone stimuli (e.g. 315 Hz, 1000 Hz), and calibration sweeps.
     * @param signal Buffer containing test signal.
     * @param numSamples Number of samples to analyze.
     * @param fundamentalHz Fundamental tone frequency in Hz (e.g. 1000.0 Hz).
     * @return THD percentage [0.0%, 100.0%]. Returns 0.0% if signal is below -80 dBFS squelch gate.
     */
    [[nodiscard]] float estimateToneThd(const float* signal, int numSamples, float fundamentalHz = 1000.0f) const noexcept;
    [[nodiscard]] float estimateFundamentalHz(const float* signal, int numSamples) const noexcept
    {
        return estimateFundamental(signal, numSamples);
    }

    // Inspection getters
    [[nodiscard]] float getCarrierRmsL() const noexcept { return stateL_.carrierRms; }
    [[nodiscard]] float getCarrierRmsR() const noexcept { return stateR_.carrierRms; }
    [[nodiscard]] float getDistortionRmsL() const noexcept { return stateL_.distortionRms; }
    [[nodiscard]] float getDistortionRmsR() const noexcept { return stateR_.distortionRms; }
    [[nodiscard]] float getSmallSignalGain() const noexcept { return smallSignalGain_; }
    void setSmallSignalGain(float g0) noexcept { smallSignalGain_ = (g0 > 0.0f) ? g0 : 1.0f; }
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }

private:
    struct ChannelState
    {
        std::array<float, kCohFftSize> cleanRing{};
        std::array<float, kCohFftSize> satRing{};
        std::array<std::array<double, kCohBins>, kCohFrames> histPxx{};
        std::array<std::array<double, kCohBins>, kCohFrames> histPyy{};
        std::array<std::array<double, kCohBins>, kCohFrames> histPxyRe{};
        std::array<std::array<double, kCohBins>, kCohFrames> histPxyIm{};
        int histPos{0};
        int ringPos{0};
        int hopCounter{0};
        int filledSamples{0};
        bool firstFrame{true};
        float carrierRms{0.0f};
        float distortionRms{0.0f};
        float thdPercent{0.0f};
    };

    void processChannel(ChannelState& state, const float* cleanIn, const float* satOut, int numSamples) noexcept;
    void evaluateCoherenceFrame(ChannelState& state, bool coldSnapAllowed) noexcept;
    [[nodiscard]] float estimateFundamental(const float* signal, int numSamples) const noexcept;
    [[nodiscard]] float estimateHarmonicThd(const float* signal, int numSamples, float fundamentalHz) const noexcept;

    juce::dsp::FFT fft_{10};
    juce::dsp::FFT cohFft_{kCohFftOrder};
    std::array<float, kCohFftSize> cohWindow_{};
    std::array<float, kCohFftSize * 2> cohCleanFft_{};
    std::array<float, kCohFftSize * 2> cohSatFft_{};
    mutable std::array<float, 2048> fftBuffer_{};
    mutable std::array<float, 2048> windowBuffer_{};

    double sampleRate_{48000.0};
    double alphaSpec_{0.94};
    ChannelState stateL_{};
    ChannelState stateR_{};
    float smallSignalGain_{1.0f};
};

} // namespace tapedb
