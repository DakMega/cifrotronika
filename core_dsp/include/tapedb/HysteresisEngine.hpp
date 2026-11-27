#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <algorithm>

namespace tapedb
{

/**
 * @brief State-space Jiles-Atherton ferromagnetic hysteresis with first-order ADAA.
 *
 * Consumes the dual 512x512 tables compiled by tape-meas from the identified
 * JA parameters (Ms, a, k, c, alpha):
 *   - lut_hysteresis_pos/neg: one-grid-step Euler update M + (dM/dH)*dh for the
 *     ascending (dH > 0) and descending (dH < 0) branches; the local slope is
 *     recovered as (table(H, M) - M) / dh.
 *
 * Per-sample algorithm (the whole core runs at 2x the host rate through a
 * polyphase halfband interpolator/decimator, 8 host samples latency):
 * 1. H[n] = clamp(x[n], -4, 4) * drive, clamped to the table field range.
 * 2. Branch on dH = H[n] - H[n-1] (micro-steps use the averaged susceptibility).
 * 3. State update: RK4 integration of dM/dH = S_branch(H, M) with sub-steps of
 *    at most two grid cells (transient-stable, orbit-closing).
 * 4. Output: mean magnetization over the integrated trajectory (boxcar average
 *    across the sample interval) - the state-space generalization of first-order
 *    ADAA, bandlimiting the nonlinear output consistently with the dynamics.
 * 4a. Record-chain AC coupling (~5 Hz) prevents DC/subsonic flux walking.
 * 4. Output normalization anchors unity gain at the nominal 0 VU level:
 *      y[n] = M[n] / (drive * chiNom), chiNom = cycled-model susceptibility
 *      measured at nominal drive (the JA initial curve is superlinear).
 *
 * The audio->field drive is calibrated at load time so that a sine at the
 * measured 3% THD MOL amplitude produces 3% THD through the actual LUT model.
 *
 * Multi-frequency profiles keep one compiled table pair per measured anchor.
 * Runtime selection brackets the fundamental in log-frequency and blends the
 * two adjacent susceptibility slices; magnetization is stored as M/Ms so a
 * changing saturation magnetization cannot clamp or reset the physical state.
 * Outside the measured range the nearest endpoint slice is held constant.
 *
 * Real-time characteristics:
 * - Algorithmic latency: 0 samples
 * - Audio thread memory allocation: 0 bytes (calibration runs in configure())
 * - FTZ/DAZ denormal protection, NaN/Inf sanitization, state clamping to +/-Ms.
 */
class HysteresisEngine
{
public:
    static constexpr int kMaxChannels = 8;
    static constexpr int kGridSize = 512;
    static constexpr float kMidpointThreshold = 1.0e-5f; // 10^-5 A/m
    static constexpr int kOversample = 2;
    static constexpr int kHalfbandTaps = 33;             // linear phase, 16-sample (internal) group delay
    static constexpr int kLatencyHostSamples = 24;       // 8 host samples (upsample) + 16 host samples (decimate) = 24 host samples delay

    HysteresisEngine() noexcept;
    ~HysteresisEngine() noexcept = default;

    HysteresisEngine(const HysteresisEngine&) = default;
    HysteresisEngine& operator=(const HysteresisEngine&) = default;
    HysteresisEngine(HysteresisEngine&&) noexcept = default;
    HysteresisEngine& operator=(HysteresisEngine&&) noexcept = default;

    /**
     * @brief Resets magnetization states M[n-1] and previous fields H[n-1] to zero.
     */
    void reset() noexcept;

    /**
     * @brief Resets state for a specific channel.
     */
    void resetChannel(int channel) noexcept;

    /**
     * @brief Prepares engine for operating sample rate, max block size, and channel count.
     */
    void prepare(double sampleRate, int maxBlockSize = 512, int numChannels = 2) noexcept;

    /**
     * @brief Configures engine from loaded .tapedb package metadata and memory-mapped tables.
     * @param package TapeDbPackage bundle containing HysteresisSpec tables and calibration.
     * @param sampleRate Host operating sample rate in Hz.
     */
    void configure(const TapeDbPackage& package, double sampleRate) noexcept;

    /**
     * @brief Configures engine directly from HysteresisSpec and CalibrationLevels.
     */
    void configure(const HysteresisSpec& spec, const CalibrationLevels& calib, double sampleRate) noexcept;

    /**
     * @brief Loads hysteresis model from package.
     */
    void loadFromPackage(const TapeDbPackage& package) noexcept
    {
        configure(package, sampleRate_);
    }

    /**
     * @brief Enables or disables hysteresis processing (transparent passthrough when bypassed).
     */
    void setBypass(bool bypass) noexcept { bypass_ = bypass; }
    [[nodiscard]] bool isBypassed() const noexcept { return bypass_; }
    void setMasterMode(bool master) noexcept { masterMode_ = master; }
    [[nodiscard]] bool isMasterMode() const noexcept { return masterMode_; }
    void setFundamental(float leftHz, float rightHz) noexcept;
    [[nodiscard]] float getActiveFrequency(int channel = 0) const noexcept;
    [[nodiscard]] bool hasMultiFrequencyModel() const noexcept { return !frequencyBank_.empty(); }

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

    /**
     * @brief Per-sample scalar processing for a specific channel.
     * @param channel Channel index (0 to kMaxChannels - 1).
     * @param inputSample Audio input sample x[n].
     * @return Saturated and anti-aliased output sample y[n].
     */
    [[nodiscard]] float processSample(int channel, float inputSample) noexcept;

    [[nodiscard]] static constexpr int getLatencySamples() noexcept { return kLatencyHostSamples; }

    // Inspection getters
    [[nodiscard]] float getStateM(int channel = 0) const noexcept;
    [[nodiscard]] float getPrevH(int channel = 0) const noexcept;
    [[nodiscard]] float getHMax(int channel = 0) const noexcept { return hMax_[static_cast<size_t>(channel)]; }
    [[nodiscard]] float getMMax(int channel = 0) const noexcept { return mMax_[static_cast<size_t>(channel)]; }
    [[nodiscard]] float getNormGainInv(int channel = 0) const noexcept { return normGainInv_[static_cast<size_t>(channel)]; }
    [[nodiscard]] bool isConfigured() const noexcept { return isConfigured_; }

private:
    struct BankChannel
    {
        std::vector<float> lutPos;
        std::vector<float> lutNeg;
        float hMin{-60000.0f}, hMax{60000.0f};
        float mMin{-350000.0f}, mMax{350000.0f};
        float invHRange{1.0f / 120000.0f}, invMRange{1.0f / 700000.0f};
        float dhStep{234.8f};
        float drive{1.0f}, outNorm{1.0f}, chi0{1.0f};
    };
    struct BankEntry
    {
        float frequencyHz{315.0f};
        std::array<BankChannel, kMaxChannels> channels;
    };

    [[nodiscard]] int configIndex(int channel) const noexcept { return masterMode_ ? 0 : channel; }
    void buildFrequencyBank(const HysteresisSpec& spec, const CalibrationLevels& calib) noexcept;
    void selectFrequency(float leftHz, float rightHz) noexcept;
    void updateFrequencyConfig(int channel, size_t lower, size_t upper, float mix) noexcept;
    [[nodiscard]] float interpolateBankTable(const BankChannel& bank, const float* table,
                                            float h, float m) const noexcept;
    [[nodiscard]] float interpolateFrequencySlope(bool ascending, float h, float m,
                                                  int channel) const noexcept;
    static void compileStateSpaceLuts(const HysteresisFrequencyModel& model, bool right,
                                      std::vector<float>& positive, std::vector<float>& negative) noexcept;
    [[nodiscard]] float interpolateTable(const float* table, float h, float m, int channel) const noexcept;
    float coreStep(int channel, float h, float& mState, float& hPrev) const noexcept;
    void calibrateDriveToMol(const HysteresisSpec& spec, const CalibrationLevels& calib, int channel) noexcept;
    [[nodiscard]] float measureNominalChi(const CalibrationLevels& calib, float fTest, int channel) const noexcept;

    static inline float flushDenormal(float val) noexcept
    {
        if (!std::isfinite(val) || std::abs(val) < 1.0e-30f)
        {
            return 0.0f;
        }
        return val;
    }

    // State per channel
    std::array<float, kMaxChannels> mState_{};
    std::array<float, kMaxChannels> hPrev_{};
    std::array<float, kMaxChannels> dcX1_{};
    std::array<float, kMaxChannels> dcY1_{};
    float dcPole_{0.999f};

    // 2x oversampling of the nonlinear state-space core (aliasing suppression):
    // polyphase halfband interpolation / decimation, rate-independent coefficients
    struct OsState
    {
        std::array<float, kHalfbandTaps> up{};
        std::array<float, kHalfbandTaps + 16> down{};
        int upIdx{0};
        int downIdx{0};
    };
    std::array<float, kHalfbandTaps> hbCoeffs_{};
    std::array<OsState, kMaxChannels> osState_{};

    [[nodiscard]] float osStep(int channel, float xAc, float& m, float& hp, OsState& os) const noexcept;

    // Table pointers (referencing TapeDbPackage storage, 512x512 float32 each)
    std::array<const float*, kMaxChannels> lutPos_{};
    std::array<const float*, kMaxChannels> lutNeg_{};

    // Audio <-> magnetic domain gain staging
    std::array<float, kMaxChannels> drive_{};
    std::array<float, kMaxChannels> outNorm_{};
    std::array<float, kMaxChannels> chi0_{};
    std::array<float, kMaxChannels> dhStep_{};

    // Grid coordinates and scaling
    std::array<float, kMaxChannels> hMin_{};
    std::array<float, kMaxChannels> hMax_{};
    std::array<float, kMaxChannels> mMin_{};
    std::array<float, kMaxChannels> mMax_{};
    std::array<float, kMaxChannels> invHRange_{};
    std::array<float, kMaxChannels> invMRange_{};
    std::array<float, kMaxChannels> normGainInv_{};
    std::array<float, kMaxChannels> msActive_{};
    std::vector<BankEntry> frequencyBank_;
    std::array<size_t, kMaxChannels> frequencyLower_{};
    std::array<size_t, kMaxChannels> frequencyUpper_{};
    std::array<float, kMaxChannels> frequencyMix_{};
    std::array<float, kMaxChannels> activeFrequency_{315.0f, 315.0f};
    double sampleRate_{96000.0};

    bool isConfigured_{false};
    bool bypass_{false};
    bool masterMode_{false};
    bool normalizedState_{false};
};

} // namespace tapedb
