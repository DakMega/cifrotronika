#pragma once

#include <tapedb/TapeDbPackage.hpp>
#include <tapedb/LinearMasterFir.hpp>
#include <tapedb/PhaseResponseFir.hpp>
#include <tapedb/HeadBumpFilter.hpp>
#include <tapedb/WallaceLinearFilter.hpp>
#include <tapedb/AzimuthAllpass.hpp>
#include <tapedb/Saturation3dEngine.hpp>
#include <tapedb/HysteresisEngine.hpp>
#include <tapedb/WowFlutterEngine.hpp>
#include <tapedb/NoiseGenerator.hpp>
#include <tapedb/ThdEstimator.hpp>
#include <tapedb/VolterraEngine.hpp>
#include <tapedb/TapeDispersionFilter.hpp>
#include <tapedb/TapeSlewRateLimiter.hpp>
#include <tapedb/FtzDaz.hpp>

#include <memory>
#include <vector>
#include <array>
#include <cstdint>
#include <algorithm>

namespace tapedb
{

/**
 * @brief Configuration parameters for preparing the TapeEngine.
 */
struct ProcessConfig
{
    double sampleRate{48000.0};
    int maxBlockSize{512};
    int numChannels{2};
};

/**
 * @brief Dynamic runtime audio parameters.
 */
struct AudioParams
{
    float inputGainDb{0.0f};
    float outputGainDb{0.0f};
    // Per-channel machine controls. With perChannelGain == false the stereo
    // inputGainDb/outputGainDb drive both channels (legacy behaviour).
    bool perChannelGain{false};
    float inputGainDbL{0.0f};
    float inputGainDbR{0.0f};
    float outputGainDbL{0.0f};
    float outputGainDbR{0.0f};
    bool inputMuteL{false};
    bool inputMuteR{false};
    bool outputMuteL{false};
    bool outputMuteR{false};
    bool monitorTapeL{true};         // false = monitor dry input on this channel
    bool monitorTapeR{true};
    float dryWet{1.0f};              // 0.0 = 100% dry, 1.0 = 100% wet
    float noiseLevel{1.0f};          // 0.0 = mute (0%), 1.0 = nominal (100%), 2.0 = +6 dB (200%)
    float wowFlutterDepth{1.0f};     // transport speed deviation multiplier (0.0x to 10.0x)
    bool bypass{false};
    bool noiseEnabled{true};         // Toggle tape bias hiss & electronics floor
    bool wowFlutterEnabled{true};    // Toggle wow & flutter pitch modulation
    bool transportSync{true};        // Multitrack transport coherence
    bool fixedLatency{true};         // Constant wet-path latency, host-compensated (no drift/splices)
    bool phaseDispersion{true};      // Toggle allpass phase dispersion (head bump LF + gap HF)
    bool slewRateLimiter{true};      // Toggle adaptive slew-rate limiter (record head eddy currents)
    bool useMeasuredVolterra{true};  // Prefer measured H2/H3 kernels when available
    bool masterMode{false};          // Common channel model, no noise or detonation
    bool azimuthEnabled{true};       // Toggle head azimuth delay & phase skew simulation
    double hostTimeSeconds{-1.0};    // Host timeline position in seconds (-1 = unavailable)
};

/**
 * @brief Real-time telemetry metering data snapshot.
 */
struct TelemetryData
{
    float inPeakL{-100.0f};
    float inPeakR{-100.0f};
    float outPeakL{-100.0f};
    float outPeakR{-100.0f};
    float inRmsL{-100.0f};
    float inRmsR{-100.0f};
    float outRmsL{-100.0f};
    float outRmsR{-100.0f};
    float inVuL{-30.0f};             // ANSI C16.5 Input VU level in dB VU (POST-gain tape drive)
    float inVuR{-30.0f};             // ANSI C16.5 Input VU level in dB VU (POST-gain tape drive)
    float inVuPeak{-100.0f};         // Post-gain input peak dBFS (drives input VU clip LED)
    float outVuL{-30.0f};            // ANSI C16.5 Output VU level in dB VU (0 VU = nominal reference)
    float outVuR{-30.0f};            // ANSI C16.5 Output VU level in dB VU (0 VU = nominal reference)
    float vuLevelL{-30.0f};          // ANSI C16.5 VU level in dB VU (alias to outVuL)
    float vuLevelR{-30.0f};          // ANSI C16.5 VU level in dB VU (alias to outVuR)
    float thdPercent{0.0f};
};

/**
 * @brief Monolithic Real-Time Digital Twin Tape Engine.
 *
 * Integrates all linear, non-linear, and modulation subsystems into an allocation-free,
 * sample-accurate audio processing chain:
 *
 * channelData -> Input Gain -> HeadBumpFilter -> WallaceLinearFilter ->
 *                Saturation3dEngine -> HysteresisEngine -> WowFlutterEngine ->
 *                NoiseGenerator -> AzimuthAllpass -> Output Gain.
 *
 * Real-time characteristics:
 * - Zero heap allocations in process().
 * - Hardware FTZ/DAZ denormal protection.
 * - Smooth parameter gain ramping to prevent audio clicks and zippering.
 * - Lock-free telemetry extraction.
 * - Full multi-channel support (mono / stereo) with symmetric azimuth delay.
 */
class TapeEngine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr float kMinTelemetryDb = -100.0f;

    TapeEngine();
    ~TapeEngine();

    TapeEngine(const TapeEngine&) = delete;
    TapeEngine& operator=(const TapeEngine&) = delete;
    TapeEngine(TapeEngine&&) noexcept = delete;
    TapeEngine& operator=(TapeEngine&&) noexcept = delete;

    /**
     * @brief Prepares all internal DSP subsystems and allocates scratch buffers.
     * All dynamic memory allocations occur strictly here. Zero allocations during process().
     */
    void prepare(const ProcessConfig& config);

    /**
     * @brief Clears all internal delay lines, filter states, and PRNG seeds.
     */
    void reset();

    /**
     * @brief Loads and configures all stages seamlessly from a parsed TapeDbPackage.
     * @param package Reference to loaded TapeDbPackage bundle.
     * @param useFlattestChannel If true, selects the flattest measured channel for symmetrical mastering.
     */
    void loadPreset(const TapeDbPackage& package, bool useFlattestChannel = false);

    /**
     * @brief Toggles flattest-channel symmetric linear response vs measured asymmetric stereo response.
     */
    void setFlattestChannelLinear(bool enabled) noexcept;

    /**
     * @brief Selects the measured-phase FIR path. Mode changes are profile changes,
     *        never audio-block operations; call before process().
     */
    void setPreciseSimulation(bool enabled) noexcept;
    [[nodiscard]] bool isPreciseSimulation() const noexcept { return preciseSimulation_; }
    [[nodiscard]] bool isPreciseActive() const noexcept { return preciseSimulation_ && phaseResponseFir_.isLoaded(); }

    /** Updates host latency compensation when a profile/latency parameter changes. */
    void configureLatency(bool fixedLatency, bool wowFlutterEnabled, bool azimuthEnabled, bool bypass,
                          bool masterMode = false) noexcept;
    [[nodiscard]] bool isFlattestChannelLinear() const noexcept
    {
        return linearMasterFir_.isFlattestChannelMode();
    }

    /**
     * @brief Real-time multi-channel block processing.
     * @param channelData Planar array of channel buffer pointers [numChannels][numSamples].
     * @param numChannels Number of channels (1 for mono, 2 for stereo).
     * @param numSamples Number of samples to process.
     * @param params Audio parameters (input/output gains, bypass).
     */
    void process(float* const* channelData, int numChannels, int numSamples, const AudioParams& params) noexcept;

    /**
     * @brief Queries latest telemetry metrics snapshot.
     */
    [[nodiscard]] TelemetryData getTelemetry() const noexcept;

    // Subsystem accessors
    [[nodiscard]] LinearMasterFir& getLinearMasterFir() noexcept { return linearMasterFir_; }
    [[nodiscard]] const LinearMasterFir& getLinearMasterFir() const noexcept { return linearMasterFir_; }

    [[nodiscard]] HeadBumpFilter& getHeadBumpFilter() noexcept { return headBumpFilter_; }
    [[nodiscard]] const HeadBumpFilter& getHeadBumpFilter() const noexcept { return headBumpFilter_; }
    [[nodiscard]] HeadBumpFilter& getHeadBumpFilterR() noexcept { return headBumpFilterR_; }
    [[nodiscard]] const HeadBumpFilter& getHeadBumpFilterR() const noexcept { return headBumpFilterR_; }

    [[nodiscard]] WallaceLinearFilter& getWallaceFilter() noexcept { return wallaceFilter_; }
    [[nodiscard]] const WallaceLinearFilter& getWallaceFilter() const noexcept { return wallaceFilter_; }

    [[nodiscard]] Saturation3dEngine& getSaturation3dEngine() noexcept { return saturation3dEngine_; }
    [[nodiscard]] const Saturation3dEngine& getSaturation3dEngine() const noexcept { return saturation3dEngine_; }

    [[nodiscard]] HysteresisEngine& getHysteresisEngine() noexcept { return hysteresisEngine_; }
    [[nodiscard]] const HysteresisEngine& getHysteresisEngine() const noexcept { return hysteresisEngine_; }

    [[nodiscard]] WowFlutterEngine& getWowFlutterEngine() noexcept { return wowFlutterEngine_; }
    [[nodiscard]] const WowFlutterEngine& getWowFlutterEngine() const noexcept { return wowFlutterEngine_; }

    [[nodiscard]] NoiseGenerator& getNoiseGenerator() noexcept { return noiseGenerator_; }
    [[nodiscard]] const NoiseGenerator& getNoiseGenerator() const noexcept { return noiseGenerator_; }

    [[nodiscard]] AzimuthAllpass& getAzimuthFilter() noexcept { return azimuthFilter_; }
    [[nodiscard]] const AzimuthAllpass& getAzimuthFilter() const noexcept { return azimuthFilter_; }

    [[nodiscard]] ThdEstimator& getThdEstimator() noexcept { return thdEstimator_; }
    [[nodiscard]] const ThdEstimator& getThdEstimator() const noexcept { return thdEstimator_; }

    [[nodiscard]] VolterraEngine& getVolterraEngine() noexcept { return volterraEngine_; }
    [[nodiscard]] const VolterraEngine& getVolterraEngine() const noexcept { return volterraEngine_; }

    [[nodiscard]] TapeDispersionFilter& getDispersionFilter() noexcept { return dispersionFilter_; }
    [[nodiscard]] const TapeDispersionFilter& getDispersionFilter() const noexcept { return dispersionFilter_; }

    [[nodiscard]] TapeSlewRateLimiter& getSlewRateLimiter() noexcept { return slewRateLimiter_; }
    [[nodiscard]] const TapeSlewRateLimiter& getSlewRateLimiter() const noexcept { return slewRateLimiter_; }

    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] int getMaxBlockSize() const noexcept { return maxBlockSize_; }
    // Latency actually incurred by the current processing mode (0 in legacy bypass).
    // Precise mode always reports its fixed, host-compensated latency.
    [[nodiscard]] int getLatencySamples() const noexcept
    {
        return reportedLatency_;
    }

    // Actual dry-path compensation delay applied on the last process() call
    // (equals the reported latency in fixed-latency mode).
    [[nodiscard]] int getChannelLatencySamples(int channel) const noexcept
    {
        const size_t ch = static_cast<size_t>(std::clamp(channel, 0, 1));
        return isPreciseActive() ? fixedLatencyPerChannel_[ch] : lastDryDelay_[ch];
    }
    [[nodiscard]] int getNumChannels() const noexcept { return numChannels_; }
    [[nodiscard]] int getTailLengthSamples() const noexcept
    {
        return isPreciseActive() ? phaseResponseFir_.getTailLengthSamples() : 0;
    }

    [[nodiscard]] std::complex<double> getPreciseTransferFunction(
        double frequencyHz, float levelVu, int channel = 0) const noexcept
    {
        return phaseResponseFir_.evaluateTransferFunction(frequencyHz, levelVu, channel);
    }

    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }
    [[nodiscard]] bool isPresetLoaded() const noexcept { return presetLoaded_; }
    [[nodiscard]] float getNominal0vuRmsDbfs() const noexcept { return nominal0vuRmsDbfs_; }

private:
    static float amplitudeToDbfs(float amp) noexcept;

    double sampleRate_{48000.0};
    int maxBlockSize_{512};
    int numChannels_{2};
    bool prepared_{false};
    bool presetLoaded_{false};

    std::array<float, kMaxChannels> prevInGain_{{1.0f, 1.0f}};
    std::array<float, kMaxChannels> prevOutGain_{{1.0f, 1.0f}};

    struct SubBassHpFilter
    {
        double b0{1.0}, b1{0.0}, b2{0.0}, a1{0.0}, a2{0.0};
        std::array<float, kMaxChannels> s1{}, s2{};
        bool enabled{false};
        float cutoffHz{30.0f};

        void reset() noexcept
        {
            s1.fill(0.0f);
            s2.fill(0.0f);
        }

        void configure(float fc, double sampleRate) noexcept
        {
            if (fc <= 10.0f || sampleRate <= 0.0)
            {
                enabled = false;
                reset();
                return;
            }
            cutoffHz = fc;
            const double w0 = 2.0 * std::numbers::pi * static_cast<double>(fc) / sampleRate;
            const double alpha = std::sin(w0) / 1.4142135623730951;
            const double cosW0 = std::cos(w0);
            const double a0 = 1.0 + alpha;
            b0 = (1.0 + cosW0) * 0.5 / a0;
            b1 = -(1.0 + cosW0) / a0;
            b2 = (1.0 + cosW0) * 0.5 / a0;
            a1 = -2.0 * cosW0 / a0;
            a2 = (1.0 - alpha) / a0;
            enabled = true;
            reset();
        }

        void process(float* const* channels, int numChannels, int numSamples) noexcept
        {
            if (!enabled || channels == nullptr || numSamples <= 0) return;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                float* data = channels[ch];
                if (data == nullptr) continue;
                float state1 = s1[static_cast<size_t>(ch)];
                float state2 = s2[static_cast<size_t>(ch)];
                for (int i = 0; i < numSamples; ++i)
                {
                    const float x = data[i];
                    const float y = static_cast<float>(b0 * x + state1);
                    state1 = static_cast<float>(b1 * x - a1 * y + state2);
                    state2 = static_cast<float>(b2 * x - a2 * y);
                    data[i] = y;
                }
                s1[static_cast<size_t>(ch)] = state1;
                s2[static_cast<size_t>(ch)] = state2;
            }
        }
    };

    void recalculateFixedLatency() noexcept;
    void ensureDryDelayCapacity() noexcept;

    // Subsystems
    LinearMasterFir linearMasterFir_;
    PhaseResponseFir phaseResponseFir_;
    SubBassHpFilter subBassHpFilter_;
    HeadBumpFilter headBumpFilter_;
    HeadBumpFilter headBumpFilterR_;
    WallaceLinearFilter wallaceFilter_;
    Saturation3dEngine saturation3dEngine_;
    HysteresisEngine hysteresisEngine_;
    WowFlutterEngine wowFlutterEngine_;
    NoiseGenerator noiseGenerator_;
    AzimuthAllpass azimuthFilter_;
    ThdEstimator thdEstimator_;
    VolterraEngine volterraEngine_;
    TapeDispersionFilter dispersionFilter_;
    TapeSlewRateLimiter slewRateLimiter_;

    // Pre-allocated scratch buffers
    std::vector<float> cleanTapL_;
    std::vector<float> cleanTapR_;
    std::vector<float> thdMeterSatL_;
    std::vector<float> thdMeterSatR_;
    std::vector<float> bypassTapL_;
    std::vector<float> bypassTapR_;
    float thdMolDriveScale_{0.0f};

    int reportedLatency_{0};
    bool fixedLatencyMode_{true};
    bool preciseSimulation_{false};
    bool configuredFixedLatency_{true};
    bool configuredWowFlutterEnabled_{true};
    bool configuredAzimuthEnabled_{true};
    bool configuredMasterMode_{false};
    bool requestedFlattestLinear_{false};
    bool configuredBypass_{false};
    int fixedLatencyTotal_{0};
    std::array<int, 2> fixedLatencyPerChannel_{{0, 0}};
    std::array<int, 2> lastDryDelay_{{0, 0}};

    // Dry path delay compensation lines (matches active wet-path latency).
    // Capacity is resized only in prepare/load/profile changes.
    std::array<std::vector<float>, kMaxChannels> dryDelayBuffers_{};
    std::array<size_t, kMaxChannels> dryDelayWritePos_{};
    std::array<size_t, kMaxChannels> dryDelayCapacity_{{1, 1}};
    std::array<size_t, kMaxChannels> dryDelayMask_{{0, 0}};

    // Time-aligned clean reference delay & AC-coupling state for THD estimator
    std::array<std::vector<float>, kMaxChannels> thdAlignDelayBuffers_{};
    std::array<size_t, kMaxChannels> thdAlignWritePos_{};
    size_t thdAlignCapacity_{4096};
    size_t thdAlignMask_{4095};
    std::array<float, kMaxChannels> thdAcDcX1_{{0.0f, 0.0f}};
    std::array<float, kMaxChannels> thdAcDcY1_{{0.0f, 0.0f}};
    float thdAcDcPole_{0.999345f};
    int prevThdNonlinearDelay_{-1};
    bool prevThdAcEnabled_{false};

    // Telemetry ballistics cache
    mutable TelemetryData telemetry_{};
    float smoothedInRmsL_{0.0f};
    float smoothedInRmsR_{0.0f};
    float smoothedOutRmsL_{0.0f};
    float smoothedOutRmsR_{0.0f};
    float smoothedInVuL_{0.0f};
    float smoothedInVuR_{0.0f};
    float smoothedOutVuL_{0.0f};
    float smoothedOutVuR_{0.0f};
    float vuVelInL_{0.0f};
    float vuVelInR_{0.0f};
    float vuVelOutL_{0.0f};
    float vuVelOutR_{0.0f};
    float nominal0vuRmsDbfs_{-13.3f};
    HeadBumpSpec dispersionHeadBump_;
    float dispersionCutoffL_{20000.0f};
    float dispersionCutoffR_{20000.0f};
    float rmsAlpha_{0.95f};
};

} // namespace tapedb
