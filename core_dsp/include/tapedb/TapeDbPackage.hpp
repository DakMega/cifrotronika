#pragma once

#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <string>
#include <vector>
#include <memory>
#include <array>
#include <cstdint>

namespace tapedb
{

class LicenseManager;

/**
 * @brief Metadata describing the captured analog tape machine and tape formulation.
 */
struct DeviceProfile
{
    std::string machineName;
    std::string serialNumber;
    std::string tapeFormulation;
    double tapeSpeedIps{15.0};
    std::string eqStandard{"NAB"};
    std::string audioInterface;
    double operatingSampleRateHz{96000.0};
    std::string notes;
};

/**
 * @brief Gain staging and reference calibration levels from manifest.json.
 */
struct CalibrationLevels
{
    float nominal0vuRmsDbfs{-13.3f};
    float dac0vuRmsDbfs{-12.0f};
    float adc0vuPeakDbfs{-18.0f};
    float maxScaleHeadroomVu{8.0f};
    float maxPeakStressDbfs{-3.5f};
    float channelImbalanceDb{0.0f};
};

/**
 * @brief Parametric low-frequency head bump resonance specification.
 */
struct HeadBumpSpec
{
    bool hasBump{false};
    float centerFrequencyHz{87.9f};
    float gainDb{2.13f};
    float qFactor{0.68f};
    std::vector<float> bCoefficients;
    std::vector<float> aCoefficients;
};

struct HysteresisFrequencyModel
{
    float frequencyHz{315.0f};
    float mol3pctHeadroomVuL{7.3f};
    float mol3pctHeadroomVuR{7.3f};
    float msAmL{350000.0f};
    float aAmL{22000.0f};
    float kAmL{4000.0f};
    float cReversibleL{0.202f};
    float alphaCouplingL{0.0001f};
    float msAmR{350000.0f};
    float aAmR{22000.0f};
    float kAmR{4000.0f};
    float cReversibleR{0.202f};
    float alphaCouplingR{0.0001f};
    bool valid{true};
};

/**
 * @brief Jiles-Atherton magnetic hysteresis state-space and ADAA tables.
 */
struct HysteresisSpec
{
    std::string type{"state_space_lut_jiles_atherton"};
    float testFrequencyHz{315.0f};
    int gridWidth{512};
    int gridHeight{512};
    float inputHRangeAm[2]{-60000.0f, 60000.0f};
    float stateMRangeAm[2]{-350000.0f, 350000.0f};
    float mol3pctHeadroomVu{7.3f};
    bool molCalibrated{false};

    // Jiles-Atherton physical constants
    float msAm{350000.0f};
    float aAm{22000.0f};
    float kAm{4000.0f};
    float cReversible{0.202f};
    float alphaCoupling{0.0001f};

    float inputHRangeAmR[2]{-60000.0f, 60000.0f};
    float stateMRangeAmR[2]{-350000.0f, 350000.0f};
    float mol3pctHeadroomVuR{7.3f};
    float msAmR{350000.0f};
    float aAmR{22000.0f};
    float kAmR{4000.0f};
    float cReversibleR{0.202f};
    float alphaCouplingR{0.0001f};
    bool hasRightChannel{false};
    bool multiFrequencyAvailable{false};
    float selectedFrequencyHz{315.0f};
    float lutSourceFrequencyHz{0.0f};
    std::vector<HysteresisFrequencyModel> frequencyModels;

    // Pre-compiled 512x512 state-space tables (1,048,576 bytes each = 262,144 float32)
    std::vector<float> lutPos;       // 512x512
    std::vector<float> lutNeg;       // 512x512
    std::vector<float> lutPosR;      // 512x512
    std::vector<float> lutNegR;      // 512x512
};

/**
 * @brief 3D dynamic high-frequency saturation differential matrix.
 */
struct Saturation3dSpec
{
    uint32_t nLevels{64};
    uint32_t nFreqs{128};
    float levelMin{-24.0f};
    float levelMax{12.0f};
    std::vector<float> gridFreqs;    // 128 float32 (512 bytes)
    std::vector<float> deltaMatrix;  // 64x128 = 8192 float32 (32,768 bytes)
};

/**
 * @brief Dual spectral noise floors (tape bias hiss and preamp electronics).
 */
struct NoiseSpec
{
    float electronicsRmsDbfsL{-89.45f};
    float electronicsRmsDbfsR{-89.09f};
    float tapeRmsDbfsL{-62.91f};
    float tapeRmsDbfsR{-61.86f};
    float cleanHissRmsDbfs{-64.0f};
    float snr0vuAWeightedL{60.0f};
    float snr0vuAWeightedR{60.0f};
    std::vector<float> noiseElectronicsPsd; // 2048 float32 (8,192 bytes)
    std::vector<float> noiseTapeHissPsd;    // 2048 float32 (8,192 bytes)
    std::vector<float> noiseElectronicsPsdL;
    std::vector<float> noiseElectronicsPsdR;
    std::vector<float> noiseTapeHissPsdL;
    std::vector<float> noiseTapeHissPsdR;
    bool tapePsdMeasuredL{false};
    bool tapePsdMeasuredR{false};
    bool electronicsPsdMeasuredL{false};
    bool electronicsPsdMeasuredR{false};
    bool captureValid{true};
    std::string provenance;
};

/**
 * @brief Discrete mechanical resonance peak from wow & flutter spectral analysis.
 */
struct DiscreteSpectralPeak
{
    float frequencyHz{0.0f};
    float amplitudeDb{0.0f};
    std::string component;
};

/**
 * @brief Mechanical wow & flutter modulation profile and PSD spectrum.
 */
struct WowFlutterSpec
{
    double speedRatio{1.0};
    float azimuthSkewRmsUs{0.0f};
    float totalWfRmsPercentL{0.0f};
    float totalWfRmsPercentR{0.0f};
    float wowRmsPercentL{0.0f};
    float wowRmsPercentR{0.0f};
    float flutterRmsPercentL{0.0f};
    float flutterRmsPercentR{0.0f};
    float peakWfPercentL{0.0f};
    float peakWfPercentR{0.0f};
    std::vector<DiscreteSpectralPeak> discretePeaks;
    std::vector<float> wowFlutterPsd; // 4096 float32 (16,384 bytes)
    std::vector<float> wowFlutterPsdL;
    std::vector<float> wowFlutterPsdR;
    std::vector<float> speedTrajectoryL;
    std::vector<float> speedTrajectoryR;
    double trajectorySampleRate{0.0};
    bool measurementValidL{true};
    bool measurementValidR{true};
    bool fallbackApplied{false};
    bool captureValid{true};
    std::string fallbackSourceChannel;
};

/**
 * @brief Morphology parameters of the low-frequency head contour 'snake'.
 */
struct HeadContourSnakeSpec
{
    bool snakeDetected{false};
    float dominantBumpHz{0.0f};
    float dominantBumpDb{0.0f};
    int numPeaks{0};
    int numDips{0};
    float avgRipplePeriodHz{0.0f};
    float effectivePoleDimMm{0.0f};
    float peakToPeakRippleDb{0.0f};
};

/**
 * @brief High-resolution measured linear frequency response and impulse response.
 */
struct LinearResponseSpec
{
    bool available{false};
    float referenceLevelVu{-2.0f};
    float cutoffHzL{20000.0f};
    float cutoffHzR{20000.0f};
    float rippleDbL{0.0f};
    float rippleDbR{0.0f};
    std::vector<float> freqs;
    std::vector<float> magnitudeDbL;
    std::vector<float> magnitudeDbR;
    std::vector<float> irLinearL;
    std::vector<float> irLinearR;
    bool irLinearConsistentL{true};
    bool irLinearConsistentR{true};
    HeadContourSnakeSpec snakeL;
    HeadContourSnakeSpec snakeR;
};

/**
 * @brief One frequency bin from phase_response_<channel>.bin.
 *
 * Sidecars are float32 LE and store records level-major, frequency-major:
 * [real, imag, confidence, group_delay_ms, excess_phase_deg].
 */
struct PhaseResponseRecord
{
    float real{0.0f};
    float imag{0.0f};
    float confidence{0.0f};
    float groupDelayMs{0.0f};
    float excessPhaseDeg{0.0f};
};

struct PhaseResponseChannel
{
    std::string filename;
    std::vector<PhaseResponseRecord> records;
};

/**
 * @brief Optional measured phase sidecar (schema 1.0).
 *
 * Magnitudes remain in the existing complementary-stitched curve data. The
 * phase records use a common-peak-aligned time reference; bulk delays are
 * retained per level so the DSP can restore and align them explicitly.
 */
struct PhaseResponseSpec
{
    bool available{false};
    int sampleRateHz{0};
    int fftSize{0};
    int frequencyBins{0};
    std::vector<float> levelsVu;
    std::vector<std::string> channels;
    std::string layout{"level_major_frequency_major_f32"};
    std::vector<std::string> recordFields;
    std::array<PhaseResponseChannel, 2> channelData;
    std::string timeReference{"common_peak_aligned"};
    std::array<std::vector<float>, 2> bulkDelaySamples;
    std::array<int, 2> alignedLatencySamples{{0, 0}};
    std::string magnitudeSource{"complementary_stitched"};
    std::string phaseSource{"measured_ir_fft"};
    juce::var apparatusCalibration;
};

/**
 * @brief Single Ground Truth saturation curve step from curves_3d_fan.json.
 */
struct GroundTruthFanStep
{
    int stepIndex{0};
    float levelVu{0.0f};
    float cutoff3dbHz{0.0f};
    float cutoff6dbHz{0.0f};
    float resp10kDb{0.0f};
    float resp15kDb{0.0f};
    float comp15kDb{0.0f};
    std::vector<float> magLeftNorm;   // Left channel smoothed magnitude
    std::vector<float> magRightNorm;  // Right channel smoothed magnitude
    std::vector<float> magStereoNorm; // Stereo average smoothed magnitude
    std::vector<float> irStereo;      // 256 impulse response taps
    std::vector<float> irLeft;
    std::vector<float> irRight;
    std::vector<float> irDeltaLeft;
    std::vector<float> irDeltaRight;
};

/**
 * @brief Ground Truth 3D fan curves parsed from curves_3d_fan.json for offline validation.
 */
struct GroundTruthFanCurves
{
    std::string name;
    int sampleRate{96000};
    std::vector<float> levelsVu;
    std::vector<float> frequencies;
    std::vector<GroundTruthFanStep> steps;
};

struct VolterraSpec
{
    bool available{false};
    double sourceSampleRateHz{96000.0};
    float maxFrequencyHz{20000.0f};
    float minLevelVu{-24.0f};
    float maxLevelVu{12.0f};
    std::vector<float> h2Left;
    std::vector<float> h2Right;
    std::vector<float> h3Left;
    std::vector<float> h3Right;
};

/**
 * @brief Authoritative parser and memory container for a .tapedb digital twin package.
 */
class TapeDbPackage
{
public:
    TapeDbPackage() = default;
    ~TapeDbPackage() = default;

    // Disallow copying to prevent duplicate allocations of multi-megabyte LUTs
    TapeDbPackage(const TapeDbPackage&) = delete;
    TapeDbPackage& operator=(const TapeDbPackage&) = delete;

    // Allow moving
    TapeDbPackage(TapeDbPackage&&) noexcept = default;
    TapeDbPackage& operator=(TapeDbPackage&&) noexcept = default;

    /**
     * @brief Loads and validates a .tapedb package directory bundle.
     * @param packageDir Directory containing manifest.json and binary LUTs.
     * @return unique_ptr to loaded TapeDbPackage.
     * @throws std::runtime_error if packageDir is invalid, manifest schema is unsupported,
     *         or any essential file is missing or corrupted.
     */
    static std::unique_ptr<TapeDbPackage> loadFromDirectory(const juce::File& packageDir);

    /**
     * @brief Loads and decrypts a protected .tpdb container strictly in RAM.
     */
    static std::unique_ptr<TapeDbPackage> loadFromTpdb(const juce::File& tpdbFile,
                                                       const LicenseManager& licenseManager);

    /**
     * @brief Loads a TapeDbPackage from an in-memory ZIP archive (used by .tpdb).
     */
    static std::unique_ptr<TapeDbPackage> loadFromZipMemory(const juce::MemoryBlock& zipBytes,
                                                            const juce::File& sourceFile);

    friend struct PackageLoader;

    // Getters mandated by PROJECT.md interface contract
    const DeviceProfile& getProfile() const noexcept { return profile; }
    const CalibrationLevels& getCalibration() const noexcept { return calibration; }
    const HeadBumpSpec& getHeadBump() const noexcept { return headBump; }
    const HeadBumpSpec& getHeadBumpR() const noexcept { return headBumpR; }
    const std::vector<float>& getWallaceFirTaps() const noexcept { return wallaceFirTaps; }
    const std::vector<float>& getWallaceFirTapsR() const noexcept { return wallaceFirTapsR; }
    float getGapWidthUm() const noexcept { return gapWidthUm; }
    float getAzimuthDelayUs() const noexcept { return azimuthDelayUs; }
    const HysteresisSpec& getHysteresis() const noexcept { return hysteresis; }
    const Saturation3dSpec& getSaturation3d() const noexcept { return saturation3d; }
    bool hasSaturation3d() const noexcept { return !saturation3d.deltaMatrix.empty() || hasGroundTruth; }
    bool hasHysteresis() const noexcept { return !hysteresis.lutPos.empty() && !hysteresis.lutNeg.empty(); }
    bool hasNoise() const noexcept { return !noise.noiseTapeHissPsd.empty() || !noise.noiseElectronicsPsd.empty(); }
    bool hasWowFlutter() const noexcept { return !wowFlutter.wowFlutterPsd.empty(); }
    bool hasWallace() const noexcept { return !wallaceFirTaps.empty(); }
    const std::vector<float>& getNoiseTapeHissPsd() const noexcept { return noise.noiseTapeHissPsd; }
    const std::vector<float>& getNoiseElectronicsPsd() const noexcept { return noise.noiseElectronicsPsd; }
    const std::vector<float>& getWowFlutterPsd() const noexcept { return wowFlutter.wowFlutterPsd; }

    // Additional comprehensive getters
    const NoiseSpec& getNoise() const noexcept { return noise; }
    const WowFlutterSpec& getWowFlutter() const noexcept { return wowFlutter; }
    float getAzimuthPhase10kDeg() const noexcept { return azimuthPhase10kDeg; }
    float getEffectiveCutoffHzL() const noexcept { return effectiveCutoffHzL; }
    float getEffectiveCutoffHzR() const noexcept { return effectiveCutoffHzR; }
    const GroundTruthFanCurves& getGroundTruthCurves() const noexcept { return groundTruthCurves; }
    bool hasGroundTruthCurves() const noexcept { return hasGroundTruth; }
    const LinearResponseSpec& getLinearResponse() const noexcept { return linearResponse; }
    bool hasLinearResponse() const noexcept { return linearResponse.available; }
    const PhaseResponseSpec& getPhaseResponse() const noexcept { return phaseResponse; }
    bool hasPhaseResponse() const noexcept { return phaseResponse.available; }
    const VolterraSpec& getVolterra() const noexcept { return volterra; }
    bool hasVolterra() const noexcept { return volterra.available; }
    const juce::File& getPackageDirectory() const noexcept { return packageDirectory; }

private:
    juce::File packageDirectory;
    DeviceProfile profile;
    CalibrationLevels calibration;
    HeadBumpSpec headBump;
    HeadBumpSpec headBumpR;
    float azimuthDelayUs{0.0f};
    float azimuthPhase10kDeg{0.0f};
    float effectiveCutoffHzL{20000.0f};
    float effectiveCutoffHzR{20000.0f};
    float gapWidthUm{0.5f};
    std::vector<float> wallaceFirTaps;
    std::vector<float> wallaceFirTapsR;
    HysteresisSpec hysteresis;
    Saturation3dSpec saturation3d;
    NoiseSpec noise;
    WowFlutterSpec wowFlutter;
    GroundTruthFanCurves groundTruthCurves;
    bool hasGroundTruth{false};
    LinearResponseSpec linearResponse;
    PhaseResponseSpec phaseResponse;
    VolterraSpec volterra;
};

} // namespace tapedb
