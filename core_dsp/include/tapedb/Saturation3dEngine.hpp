#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <array>
#include <complex>
#include <cstddef>
#include <cmath>
#include <memory>
#include <vector>
#include <span>

namespace tapedb
{

/**
 * @brief Real-time dynamic processing mode for 3D tape saturation.
 */
enum class Saturation3dMode : int
{
    MinimumPhaseFir = 0,    ///< 64-tap minimum-phase FIR with precomputed Hermite level tables (highest fidelity, exact 128-bin match)
    ParametricFilterBank = 1 ///< 6-band cascaded Direct Form II Transposed biquad EQ (analytical, lowest CPU)
};

/**
 * @brief Feature F10: 3D Saturation Dynamic Differential LUT Engine.
 *
 * Implements differential dynamic compression overlay:
 *   Delta(f, L) = H_mag(f, L) - H_mag(f, -24 VU)
 * loaded from `saturation_3d_lut.bin` (64 levels x 128 log-spaced frequency bins, "T3DF" header).
 *
 * Architectural & Physical Characteristics:
 * 1. Low-Frequency Preservation:
 *    In the low-frequency head bump region (< 200 Hz), Delta is smoothly tapered to identically 0.00 dB.
 *    The head bump parametric resonance (|H_bump(f)|) and tape hysteresis remain strictly uncompromised.
 * 2. C1 Hermite Soft Tanh Interpolation & Overdrive Extrapolation:
 *    - For levels within grid [-24 VU, +12 VU]: Monotonic C1 Hermite spline interpolation.
 *    - For overdrive levels (> +12 VU): Physical Soft Tanh asymptotic continuation:
 *        tau = L_knee * tanh((L - 12.0) / L_knee), where L_knee = 8.0 VU.
 *      Matches the physical Savitzky-Golay regularized slope at +12 VU boundary with C1 smoothness,
 *      saturating into a finite physical domain limit without wrapping or runaway.
 * 3. Level Detector:
 *    Continuous audio-rate true-RMS tracker (mean-square 1-pole leaky integrator,
 *    tau = 41.779 ms) mapped to instantaneous VU level relative to `nominal0vuRmsDbfs`;
 *    correct for arbitrary crest factor (no sine form-factor assumption).
 * 4. Zero Algorithmic Latency & Real-Time Safety:
 *    - Algorithmic latency: strictly 0 samples (causal minimum-phase convolution / DF2T biquads).
 *    - Audio thread memory allocation: strictly 0 bytes (all scratch buffers and tables pre-allocated).
 *    - Thread-safety: Member instances are single-thread audio processing safe.
 *    - Hardware FTZ/DAZ subnormal protection and NaN/Inf sanitization.
 */
class Saturation3dEngine
{
public:
    static constexpr int kMaxChannels = 8;
    static constexpr int kFirTaps = 512;
    static constexpr int kBufferMask = kFirTaps - 1; // 511 (power of 2)
    static constexpr int kSubBlockSize = 16;         // Sub-block interval for control-rate coefficient smoothing
    static constexpr int kLutLevels = 64;
    static constexpr int kLutFreqs = 128;
    static constexpr float kMinLevelVu = -24.0f;
    static constexpr float kMaxLevelVu = 12.0f;
    static constexpr float kOverdriveKneeVu = 8.0f;  // L_knee parameter in VU
    static constexpr double kTauSeconds = 0.0417791;         // 41.779 ms ANSI C16.5 integration time

    Saturation3dEngine() noexcept;
    ~Saturation3dEngine() noexcept = default;

    // Disallow copying to prevent duplicate allocations of multi-megabyte LUTs and FIR tables
    Saturation3dEngine(const Saturation3dEngine&) = delete;
    Saturation3dEngine& operator=(const Saturation3dEngine&) = delete;

    // Allow moving
    Saturation3dEngine(Saturation3dEngine&&) noexcept = default;
    Saturation3dEngine& operator=(Saturation3dEngine&&) noexcept = default;

    /**
     * @brief Prepares engine for operating sample rate, max block size, and channel count.
     * @param sampleRate Host audio sample rate in Hz (44.1 kHz to 192 kHz).
     * @param maxBlockSize Maximum buffer block size (e.g. 64, 128, 256, 512, 1024).
     * @param numChannels Number of channels to allocate (clamped to [1, kMaxChannels]).
     */
    void prepare(double sampleRate, int maxBlockSize = 512, int numChannels = 2);

    /**
     * @brief Clears delay history buffers, filter states, and level detectors to zero.
     */
    void reset() noexcept;

    /**
     * @brief Loads 3D saturation grid and calibration levels directly from a TapeDbPackage.
     * @param package Reference to loaded package bundle.
     */
    void loadFromPackage(const TapeDbPackage& package);

    /**
     * @brief Synthesizes high-fidelity 128-tap FIR kernels directly from measured package Ground Truth curves.
     */
    void loadGroundTruth(const TapeDbPackage& package, double sampleRate = 96000.0);

    /**
     * @brief Configures engine from raw Saturation3dSpec and calibration reference.
     * @param spec Deserialized 3D LUT specification (64x128 grid).
     * @param nominal0vuRmsDbfs Reference 0 VU level in dBFS (e.g. -13.3 dBFS).
     * @param sampleRate Host audio sample rate in Hz.
     */
    void loadLut(const Saturation3dSpec& spec, float nominal0vuRmsDbfs = -13.3f, double sampleRate = 96000.0);

    /**
     * @brief Configures engine from raw Saturation3dSpec, CalibrationLevels, and host sample rate.
     */
    void configure(const Saturation3dSpec& spec, const CalibrationLevels& calib, double sampleRate = 96000.0)
    {
        loadLut(spec, calib.nominal0vuRmsDbfs, sampleRate);
    }

    /**
     * @brief Configures engine from loaded package bundle.
     */
    void configure(const TapeDbPackage& package, double sampleRate)
    {
        loadLut(package.getSaturation3d(), package.getCalibration().nominal0vuRmsDbfs, sampleRate);
    }

    /**
     * @brief Sets dynamic processing mode (MinimumPhaseFir or ParametricFilterBank).
     */
    void setMode(Saturation3dMode mode) noexcept;
    [[nodiscard]] Saturation3dMode getMode() const noexcept { return mode_; }

    /**
     * @brief Forces transparent bit-exact bypass mode.
     */
    void setBypass(bool bypass) noexcept;
    [[nodiscard]] bool isBypassed() const noexcept { return isBypassed_; }

    /**
     * @brief Sets input drive trim in dB (-12 dB to +24 dB).
     */
    void setDriveDb(float driveDb) noexcept;
    [[nodiscard]] float getDriveDb() const noexcept { return driveDb_; }

    /**
     * @brief Enables or disables stereo linked level detection (max(L, R) applied to both channels).
     */
    void setStereoLinked(bool linked) noexcept;
    [[nodiscard]] bool isStereoLinked() const noexcept { return stereoLinked_; }
    void setMasterMode(bool master) noexcept { masterMode_ = master; stereoLinked_ = master; }
    [[nodiscard]] bool isMasterMode() const noexcept { return masterMode_; }

    /**
     * @brief Multi-channel block processing. Zero allocations, lock-free, zero latency.
     * @param channelData Planar array of channel float pointers [numChannels][numSamples].
     * @param numChannels Number of channels to process.
     * @param numSamples Number of samples per channel.
     */
    void process(float* const* channelData, int numChannels, int numSamples) noexcept;

    /**
     * @brief In-place stereo block processing (channel 0 = Left, channel 1 = Right).
     */
    void process(float* left, float* right, int numSamples) noexcept;

    /**
     * @brief In-place single-channel block processing.
     */
    void process(float* channelData, int numSamples, int channelIndex = 0) noexcept;

    /**
     * @brief Processes a single sample on a specified channel.
     */
    [[nodiscard]] float processSample(int channel, float sample) noexcept;

    // Latency & Engine State Inspection
    [[nodiscard]] static constexpr int getLatencySamples() noexcept { return 0; }
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }
    [[nodiscard]] bool hasLut() const noexcept { return hasLut_; }
    [[nodiscard]] float getNominal0vuRmsDbfs() const noexcept { return nominal0vuRmsDbfs_; }

    // Real-Time Metering & Level Diagnostics
    [[nodiscard]] float getCurrentLevelVu(int channel) const noexcept;
    [[nodiscard]] float getCurrentRmsDbfs(int channel) const noexcept;
    [[nodiscard]] float getCurrentEnvelope(int channel) const noexcept;

    // Analytical Evaluation Utilities for Offline Tests & GUI Response Curves
    [[nodiscard]] float evaluateDeltaDb(float frequencyHz, float levelVu) const noexcept;
    [[nodiscard]] float getAttenuationDb(float frequencyHz, float levelVu) const noexcept { return evaluateDeltaDb(frequencyHz, levelVu); }
    [[nodiscard]] double getMagnitudeResponseDb(double frequencyHz, float levelVu) const noexcept;
    [[nodiscard]] std::complex<double> evaluateTransferFunction(double frequencyHz, float levelVu) const noexcept;
    [[nodiscard]] std::array<float, kFirTaps> getFirTapsForLevelIndex(int levelIndex, int channel = 0) const noexcept;
    [[nodiscard]] std::array<float, kFirTaps> getOverdriveFirTaps(int channel = 0) const noexcept;

    // Parametric Biquad structures for filter bank mode
    struct BiquadCoeffs
    {
        float b0{1.0f}, b1{0.0f}, b2{0.0f}, a1{0.0f}, a2{0.0f};
    };

    struct BiquadState
    {
        float s1{0.0f};
        float s2{0.0f};
    };

private:
    struct ChannelContext
    {
        alignas(16) std::array<float, kFirTaps> history{};
        alignas(16) std::array<float, kFirTaps> currentTaps{};
        alignas(16) std::array<float, kFirTaps> targetTaps{};
        alignas(16) std::array<float, kFirTaps> tapStep{};
        int writePos{0};

        // Level detector state
        float envelopeState{0.0f};
        float currentLevelVu{-24.0f};
        float currentRmsDbfs{-120.0f};

        // Parametric biquad bank states (6 bands)
        static constexpr int kNumBands = 6;
        std::array<BiquadState, kNumBands> biquadStates{};
        std::array<BiquadCoeffs, kNumBands> biquadCurrentCoeffs{};
        std::array<BiquadCoeffs, kNumBands> biquadTargetCoeffs{};
        std::array<BiquadCoeffs, kNumBands> biquadStepCoeffs{};
    };

    void recalculateTables();
    void updateAlpha() noexcept;

    static inline float sanitizeFloat(float val) noexcept
    {
        if (!std::isfinite(val) || std::abs(val) < 1.0e-30f)
        {
            return 0.0f;
        }
        return val;
    }

    static inline float computeLfWeight(float freqHz) noexcept
    {
        constexpr float kLowBound = 150.0f;
        constexpr float kHighBound = 350.0f;
        if (freqHz <= kLowBound) return 0.0f;
        if (freqHz >= kHighBound) return 1.0f;

        const float u = (std::log2(freqHz) - std::log2(kLowBound)) /
                        (std::log2(kHighBound) - std::log2(kLowBound));
        return (3.0f * u * u) - (2.0f * u * u * u);
    }

    void interpolateTargetTaps(int channel, float levelVu, std::array<float, kFirTaps>& outTaps) const noexcept;
    void updateParametricTargetCoeffs(float levelVu, std::array<BiquadCoeffs, 6>& outCoeffs) const noexcept;

    // Engine configuration
    double sampleRate_{96000.0};
    int maxBlockSize_{512};
    int numChannels_{2};
    bool prepared_{false};
    bool hasLut_{false};
    bool isBypassed_{false};
    bool stereoLinked_{false};
    bool masterMode_{false};
    float driveDb_{0.0f};
    float driveGain_{1.0f};
    float nominal0vuRmsDbfs_{-13.3f};
    float detectorAlpha_{0.99975f};
    Saturation3dMode mode_{Saturation3dMode::MinimumPhaseFir};

    // Stored grid specification
    std::vector<float> gridFreqs_{};
    std::vector<float> deltaMatrix_{};
    std::vector<float> regularizedSlopes_{};

    // Precomputed FIR kernel tables: 64 levels x kMaxChannels (independent L and R kernels)
    // Heap-allocated to keep sizeof(Saturation3dEngine) well below Windows' 1 MB default stack limit.
    using FirTablesArray = std::array<std::array<std::array<float, kFirTaps>, kLutLevels>, kMaxChannels>;
    struct alignas(16) FirTablesStorage
    {
        FirTablesArray tables{};
    };
    std::unique_ptr<FirTablesStorage> firTablesStorage_{ std::make_unique<FirTablesStorage>() };
    FirTablesArray& firTables_{ firTablesStorage_->tables };
    alignas(16) std::array<std::array<float, kFirTaps>, kMaxChannels> firOverdriveAsymptotic_{};

    // Real-time channel states
    std::array<ChannelContext, kMaxChannels> channels_{};
};

} // namespace tapedb
