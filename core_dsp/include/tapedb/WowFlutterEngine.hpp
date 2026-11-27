#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <array>
#include <vector>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <algorithm>

namespace tapedb
{

/**
 * @brief Discrete mechanical and stochastic tape transport pitch modulation engine.
 *
 * Simulates analog tape wow, flutter, and transport speed irregularities via a high-precision
 * circular fractional delay line with 4-point Hermite (Catmull-Rom) cubic interpolation.
 *
 * Core subsystems:
 * 1. Discrete Mechanical Wow Oscillators:
 *    Simulates capstan shaft eccentricity (typically 4-10 Hz) and supply/takeup reel wobble
 *    (0.2-1.5 Hz) derived from discrete spectral peaks in manifest.json.
 * 2. Measured-spectrum stochastic modulation:
 *    Flutter (6-200 Hz) and residual wow (0.1-6 Hz) noise are shaped by FIR filters
 *    designed from the measured 4096-bin relative modulation spectrum with the
 *    physical speed-to-delay conversion 1/(2*pi*f), scaled to the measured band
 *    RMS values (discrete peaks carry their measured share of the wow band).
 * 2a. Net speed error (speed_ratio): bounded delay drift with click-free splice
 *    crossfade resets, reproducing the measured average transport speed offset.
 * 3. Dynamic Azimuth Skew Wobble:
 *    Applies differential microsecond-scale delay modulation between Left and Right channels
 *    calibrated to azimuth_skew_rms_us.
 * 4. 4-Point Hermite Cubic Fractional Interpolator:
 *    C1-continuous fractional delay sampling with strictly flat magnitude response (< 0.05 dB
 *    passband ripple up to Nyquist) and zero audible stepping or zipper noise.
 *
 * Real-time characteristics:
 * - Algorithmic latency: base delay tau_base (typically 1.5 ms, fully compensated in host DAW if required)
 * - Audio thread memory allocation: 0 bytes (100% allocation-free)
 * - Hardware FTZ/DAZ subnormal protection.
 */
class WowFlutterEngine
{
public:
    static constexpr int kMaxChannels = 8;
    static constexpr int kDelayCapacity = 8192; // Power of 2 (covers up to 42 ms at 192 kHz)
    static constexpr int kBufferMask = kDelayCapacity - 1; // 8191
    static constexpr int kMaxDiscretePeaks = 8;
    static constexpr int kShapeTaps = 1024;
    static constexpr int kShapeMask = kShapeTaps - 1;

    struct DiscreteOscillator
    {
        float frequencyHz{0.0f};
        float phaseStep{0.0f};
        float phase{0.0f};
        // Recursive rotation state (avoids per-sample cos() calls)
        float cosPh{1.0f};
        float sinPh{0.0f};
        float cosStep{1.0f};
        float sinStep{0.0f};
        float delayAmplitudeSamples{0.0f};
        bool active{false};
    };

    WowFlutterEngine() noexcept;
    ~WowFlutterEngine() noexcept = default;

    WowFlutterEngine(const WowFlutterEngine&) = default;
    WowFlutterEngine& operator=(const WowFlutterEngine&) = default;
    WowFlutterEngine(WowFlutterEngine&&) noexcept = default;
    WowFlutterEngine& operator=(WowFlutterEngine&&) noexcept = default;

    /**
     * @brief Resets circular delay lines, oscillator phases, and stochastic filter states.
     */
    void reset() noexcept;

    /**
     * @brief Prepares delay buffers and allocates maximum capacity for operating sample rate.
     */
    void prepare(double sampleRate, int maxBlockSize = 512, int numChannels = 2);

    /**
     * @brief Configures mechanical resonance peaks, flutter depth, and skew from .tapedb package.
     * @param package Loaded TapeDbPackage containing WowFlutterSpec and CalibrationLevels.
     * @param sampleRate Host operating sample rate in Hz.
     */
    void configure(const TapeDbPackage& package, double sampleRate) noexcept;

    /**
     * @brief Configures mechanical resonance peaks, flutter depth, and skew directly from WowFlutterSpec.
     */
    void configure(const WowFlutterSpec& spec, double sampleRate) noexcept;

    /**
     * @brief Loads wow & flutter profile directly from package.
     */
    void loadFromPackage(const TapeDbPackage& package) noexcept
    {
        configure(package, sampleRate_);
    }

    /**
     * @brief Controls wow & flutter speed deviation multiplier (0.0 = off / pristine, 1.0 = authentic, 10.0 = caricature).
     */
    void setDepth(float depth) noexcept { depth_ = std::clamp(depth, 0.0f, 15.0f); }
    [[nodiscard]] float getDepth() const noexcept { return depth_; }
    void setMasterMode(bool master) noexcept { masterMode_ = master; }
    [[nodiscard]] bool isMasterMode() const noexcept { return masterMode_; }

    // Fixed-latency mode keeps the base delay fixed and wraps net-speed phase
    // with a short correlation-compensated crossfade.
    void setFixedLatency(bool fixed) noexcept
    {
        if (fixedLatency_ == fixed)
            return;
        fixedLatency_ = fixed;
        resetDriftState();
    }
    [[nodiscard]] bool isFixedLatency() const noexcept { return fixedLatency_; }

    /**
     * @brief Manually forces bypass (transparent passthrough).
     */
    void setBypass(bool bypass) noexcept { bypass_ = bypass; }
    [[nodiscard]] bool isBypassed() const noexcept { return bypass_; }

    /**
     * @brief Sets host timeline position for multitrack tape transport synchronization.
     * @param timeInSeconds DAW playhead timeline position in seconds.
     * @param syncEnabled If true, locks mechanical oscillator phases to the host clock.
     */
    void setHostPosition(double timeInSeconds, bool syncEnabled) noexcept
    {
        syncEnabled_ = syncEnabled;
        hostTimeSeconds_ = timeInSeconds;
    }
    [[nodiscard]] bool isTransportSyncEnabled() const noexcept { return syncEnabled_; }

    /**
     * @brief In-place block processing for stereo audio (Left = channel 0, Right = channel 1).
     */
    void process(float* left, float* right, int numSamples) noexcept;

    /**
     * @brief In-place block processing for multi-channel audio buffer array.
     */
    void process(float* const* channelData, int numChannels, int numSamples) noexcept;

    /**
     * @brief In-place block processing for a specific channel.
     */
    void processChannel(int channel, float* channelData, int numSamples) noexcept;

    // Inspection getters
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] float getBaseDelaySamples() const noexcept { return baseDelaySamples_; }
    [[nodiscard]] float getTotalWfRmsPercent() const noexcept { return totalWfRmsPercent_; }
    [[nodiscard]] float getAzimuthSkewRmsUs() const noexcept { return azimuthSkewRmsUs_; }
    [[nodiscard]] bool isConfigured() const noexcept { return isConfigured_; }
    [[nodiscard]] float getDriftSamples() const noexcept { return static_cast<float>(driftPhase_); }
    [[nodiscard]] double getSpeedRatio() const noexcept { return speedRatio_; }
    [[nodiscard]] bool hasMeasuredTrajectory() const noexcept { return hasMeasuredTrajectory_; }

private:
    void resetDriftState() noexcept;
    [[nodiscard]] float estimateWrapCorrelation() const noexcept;
    // Fast xorshift32 PRNG for stochastic Brownian flutter
    inline float nextRandomUniform() noexcept
    {
        if (prngState_ == 0u)
            prngState_ = 0x12345678u;
        prngState_ ^= prngState_ << 13;
        prngState_ ^= prngState_ >> 17;
        prngState_ ^= prngState_ << 5;
        // Uniform in [-1.0, +1.0]
        return static_cast<float>(static_cast<int32_t>(prngState_)) * 4.6566129e-10f;
    }

    static inline float flushDenormal(float val) noexcept
    {
        if (!std::isfinite(val) || std::abs(val) < 1.0e-30f)
        {
            return 0.0f;
        }
        return val;
    }

    [[nodiscard]] static float readHermite(const float* buf, int w, float delay) noexcept
    {
        const float safeDelay = std::isfinite(delay) ? delay : 4.0f;
        const float rFloat = static_cast<float>(w) - safeDelay;
        const int rInt = static_cast<int>(std::floor(rFloat));
        const float alpha = rFloat - static_cast<float>(rInt);
        const int idxM1 = (rInt - 1 + kDelayCapacity) & kBufferMask;
        const int idx0  = (rInt + kDelayCapacity) & kBufferMask;
        const int idx1  = (rInt + 1 + kDelayCapacity) & kBufferMask;
        const int idx2  = (rInt + 2 + kDelayCapacity) & kBufferMask;
        const float yM1 = buf[idxM1];
        const float y0  = buf[idx0];
        const float y1  = buf[idx1];
        const float y2  = buf[idx2];
        const float c0 = y0;
        const float c1 = 0.5f * (y1 - yM1);
        const float c2 = yM1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        const float c3 = 0.5f * (y2 - yM1) + 1.5f * (y0 - y1);
        return flushDenormal(((c3 * alpha + c2) * alpha + c1) * alpha + c0);
    }

    [[nodiscard]] float modulationSample(int channel, bool advanceOscillators) noexcept;
    [[nodiscard]] float measuredDelaySample(int channel, double timeSeconds) const noexcept;

    void designDelayShapeFir(const std::vector<float>& relSpectrumDb,
                             const std::vector<float>& peakFreqs,
                             float fLow, float fHigh, float bandRmsPercent, double designSampleRate,
                             std::array<float, kShapeTaps>& outTaps, float& outScaleSamples) noexcept;

    // Circular delay buffer per channel
    std::array<std::vector<float>, kMaxChannels> delayBuffers_{};
    std::array<int, kMaxChannels> writePos_{};

    // Discrete mechanical wow & flutter oscillators
    std::array<DiscreteOscillator, kMaxDiscretePeaks> oscillators_{};
    int numOscillators_{0};
    int rotNormCounter_{0};

    // Stochastic modulation: measured-spectrum shaping FIRs (unit L2 energy),
    // output scales convert unit-variance noise to delay-modulation RMS samples.
    std::array<std::array<float, kShapeTaps>, kMaxChannels> flutterShapeTaps_{};
    std::array<std::array<float, kShapeTaps>, kMaxChannels> wowShapeTaps_{};
    std::array<std::array<float, kShapeTaps>, kMaxChannels> flutterHist_{};
    std::array<std::array<float, kShapeTaps>, kMaxChannels> wowHist_{};
    std::array<int, kMaxChannels> flutterHistIdx_{};
    std::array<int, kMaxChannels> wowHistIdx_{};
    std::array<float, kMaxChannels> flutterScaleSamples_{};
    std::array<float, kMaxChannels> wowScaleSamples_{};
    std::array<float, kMaxChannels> oscillatorGain_{};
    std::array<bool, kMaxChannels> hasMeasuredSpectrum_{};
    std::array<std::vector<float>, kMaxChannels> delayTrajectory_{};
    double trajectoryDuration_{0.0};
    double trajectorySampleRate_{0.0};
    double transportTime_{0.0};
    bool hasMeasuredTrajectory_{false};

    int ctrlDecim_{1};
    std::array<int, kMaxChannels> ctrlCounter_{};
    std::array<float, kMaxChannels> flutterPrev_{};
    std::array<float, kMaxChannels> flutterCur_{};
    std::array<float, kMaxChannels> wowPrev_{};
    std::array<float, kMaxChannels> wowCur_{};

    // Legacy Brownian fallback (only when no measured spectrum is present)
    std::array<float, kMaxChannels> brownianState_{};
    float brownianAlpha_{0.995f};
    std::array<float, kMaxChannels> brownianAmplitudeSamples_{};
    uint32_t prngState_{0x12345678u};

    // Net transport speed error: bounded phase drift with crossfades
    bool fixedLatency_{false};
    double speedRatio_{1.0};
    double driftPhase_{0.0};
    double driftLimit_{1024.0};
    double fixedDriftBound_{960.0};
    int spliceRemaining_{0};
    int spliceLength_{2048};
    int spliceSign_{0};
    bool spliceTargetZero_{false};
    float spliceCorrelation_{0.0f};

    // Interchannel azimuth skew tape weave
    float azimuthSkewRmsUs_{0.72f};
    float skewAmplitudeSamples_{0.07f};
    float skewState_{0.0f};
    float skewAlpha_{0.999f};
    float skewGain_{1.0f};

    // Nominal base center delay
    float baseDelaySamples_{144.0f}; // ~1.5 ms at 96 kHz
    float totalWfRmsPercent_{0.22f};
    float depth_{1.0f};
    bool masterMode_{false};
    double sampleRate_{96000.0};

    bool isConfigured_{false};
    bool bypass_{false};
    bool syncEnabled_{true};
    double hostTimeSeconds_{-1.0};
};

} // namespace tapedb
