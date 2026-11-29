#include "TestHarness.hpp"

#include <tapedb/TapeDbPackage.hpp>
#include <tapedb/HeadBumpFilter.hpp>
#include <tapedb/WallaceLinearFilter.hpp>
#include <tapedb/AzimuthAllpass.hpp>
#include <tapedb/Saturation3dEngine.hpp>
#include <tapedb/HysteresisEngine.hpp>
#include <tapedb/WowFlutterEngine.hpp>
#include <tapedb/NoiseGenerator.hpp>
#include <tapedb/ThdEstimator.hpp>
#include <tapedb/VolterraEngine.hpp>
#include <tapedb/TapeEngine.hpp>

#include <cmath>
#include <vector>
#include <array>
#include <numbers>
#include <algorithm>
#include <iostream>
#include <cstdlib>

namespace
{

juce::File getDocumentsDir()
{
    if (const char* envDir = std::getenv("TAPEDB_TEST_DIR"))
    {
        juce::File dir(envDir);
        if (dir.isDirectory())
            return dir;
    }
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
}

const char* const kPresetNames[5] = {
    "Fostex_R8_Ampex_457_156789.tapedb",
    "Электроника-004_Ampex_457.tapedb",
    "Электроника-004_BASF_LP35.tapedb",
    "Электроника-004_TDK_LX.tapedb",
    "Электроника-004_Свема_Тип_А_4409-6Б.tapedb"
};

const double kStandardSampleRates[6] = {
    44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0
};

void generateSineWave(std::vector<float>& buffer, double freqHz, double sampleRate, float amplitude = 1.0f)
{
    const double omega = 2.0 * std::numbers::pi * freqHz / sampleRate;
    for (size_t i = 0; i < buffer.size(); ++i)
    {
        buffer[i] = amplitude * static_cast<float>(std::sin(omega * static_cast<double>(i)));
    }
}

float calculateRms(const float* buffer, int numSamples)
{
    if (buffer == nullptr || numSamples <= 0) return 0.0f;
    double sumSq = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        sumSq += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
    return static_cast<float>(std::sqrt(sumSq / static_cast<double>(numSamples)));
}

double computeSpectralPowerAt(const float* buffer, int numSamples, double freqHz, double sampleRate)
{
    if (buffer == nullptr || numSamples <= 0) return 0.0;
    const double omega = 2.0 * std::numbers::pi * freqHz / sampleRate;
    double re = 0.0;
    double im = 0.0;
    double sumW = 0.0;

    for (int n = 0; n < numSamples; ++n)
    {
        const double w = 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * n / numSamples));
        const double x = static_cast<double>(buffer[n]) * w;
        re += x * std::cos(omega * n);
        im -= x * std::sin(omega * n);
        sumW += w;
    }
    if (sumW <= 0.0) return 0.0;
    const double mag = (2.0 * std::sqrt(re * re + im * im)) / sumW;
    return mag * mag * 0.5; // RMS power
}

} // anonymous namespace

// =============================================================================
// Suite 1: ThdEstimator Tests
// =============================================================================

TEST_CASE(NonlinearDsp, ThdEstimator_PureSineZeroThd)
{
    tapedb::ThdEstimator estimator;
    estimator.prepare(48000.0);

    constexpr int N = 4096;
    std::vector<float> sine(N);
    generateSineWave(sine, 1000.0, 48000.0, 0.707f); // -3 dBFS sine

    // 1. Test analytical tone THD
    const float toneThd = estimator.estimateToneThd(sine.data(), N, 1000.0f);
    EXPECT_NEAR(toneThd, 0.0f, 0.05f);

    // 2. Test real-time residual process with linear passthrough
    estimator.process(sine.data(), nullptr, sine.data(), nullptr, N);
    const float streamThd = estimator.getThdPercent();
    EXPECT_NEAR(streamThd, 0.0f, 0.05f);
}

TEST_CASE(NonlinearDsp, ThdEstimator_ClippedSinePositiveThd)
{
    tapedb::ThdEstimator estimator;
    estimator.prepare(48000.0);

    constexpr int N = 4096;
    std::vector<float> clean(N);
    std::vector<float> saturated(N);
    generateSineWave(clean, 1000.0, 48000.0, 1.0f);

    // Apply soft saturation y = tanh(2.5 * x)
    for (int i = 0; i < N; ++i)
    {
        saturated[i] = std::tanh(2.5f * clean[i]);
    }

    // 1. Analytical tone THD should detect clear harmonic distortion (between 3% and 35%)
    const float toneThd = estimator.estimateToneThd(saturated.data(), N, 1000.0f);
    EXPECT_TRUE(toneThd >= 3.0f);
    EXPECT_TRUE(toneThd <= 35.0f);

    // 2. Real-time residual process
    estimator.process(clean.data(), nullptr, saturated.data(), nullptr, N);
    const float streamThd = estimator.getThdPercent();
    EXPECT_TRUE(streamThd >= 3.0f);
    EXPECT_TRUE(streamThd <= 35.0f);
}

TEST_CASE(NonlinearDsp, ThdEstimator_SilenceSquelchGate)
{
    tapedb::ThdEstimator estimator;
    estimator.prepare(48000.0);

    constexpr int N = 2048;
    std::vector<float> silence(N, 0.0f);
    std::vector<float> subThresholdNoise(N, 1.0e-5f); // -100 dBFS, below -80 dBFS gate

    // 1. Pure silence tone THD must be strictly 0.0%
    EXPECT_EQ(estimator.estimateToneThd(silence.data(), N, 1000.0f), 0.0f);

    // 2. Sub-threshold carrier tone THD must be squelched to 0.0%
    EXPECT_EQ(estimator.estimateToneThd(subThresholdNoise.data(), N, 1000.0f), 0.0f);

    // 3. Real-time residual process under silence
    estimator.process(silence.data(), nullptr, silence.data(), nullptr, N);
    EXPECT_EQ(estimator.getThdPercent(), 0.0f);

    // 4. Real-time residual process with sub-threshold signal
    estimator.process(subThresholdNoise.data(), nullptr, subThresholdNoise.data(), nullptr, N);
    EXPECT_EQ(estimator.getThdPercent(), 0.0f);
}

TEST_CASE(NonlinearDsp, ThdEstimator_MusicOvertonesZeroFalsePositives)
{
    tapedb::ThdEstimator estimator;
    estimator.prepare(48000.0);

    // Rich harmonic musical chord with dynamic transients across 128-sample host blocks
    constexpr int kBlockSize = 128;
    constexpr int kBlocks = 40;
    std::vector<float> block(kBlockSize);
    for (int b = 0; b < kBlocks; ++b)
    {
        const double env = (b >= 12 && b <= 16) ? 1.0 : 0.25;
        for (int i = 0; i < kBlockSize; ++i)
        {
            const double t = static_cast<double>(b * kBlockSize + i) / 48000.0;
            block[static_cast<size_t>(i)] = static_cast<float>(env * (
                0.22 * std::sin(2.0 * std::numbers::pi * 110.0 * t) +
                0.15 * std::sin(2.0 * std::numbers::pi * 220.0 * t) +
                0.11 * std::sin(2.0 * std::numbers::pi * 330.0 * t) +
                0.08 * std::sin(2.0 * std::numbers::pi * 550.0 * t) +
                0.06 * std::sin(2.0 * std::numbers::pi * 1100.0 * t) +
                0.04 * std::sin(2.0 * std::numbers::pi * 3800.0 * t)));
        }
        estimator.process(block.data(), block.data(), block.data(), block.data(), kBlockSize);
    }
    EXPECT_NEAR(estimator.getThdPercent(), 0.0f, 0.05f);
}

TEST_CASE(NonlinearDsp, TapeEngine_ThdTracksSaturationAndDryWet)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 256, 2});
    engine.loadPreset(*package);

    constexpr int kBlockSize = 256;
    constexpr int kBlocks = 40;
    std::vector<float> left(kBlockSize);
    std::vector<float> right(kBlockSize);
    const float nomAmp = std::pow(10.0f, package->getCalibration().nominal0vuRmsDbfs / 20.0f) * 1.41421356f;

    auto runDrive = [&](float inputGainDb, float dryWet, bool bypass, bool singleTone = false) -> float
    {
        engine.reset();
        tapedb::AudioParams p;
        p.inputGainDb = inputGainDb;
        p.dryWet = dryWet;
        p.bypass = bypass;
        p.noiseEnabled = false;
        p.wowFlutterEnabled = false;
        for (int b = 0; b < kBlocks; ++b)
        {
            for (int i = 0; i < kBlockSize; ++i)
            {
                const double t = static_cast<double>(b * kBlockSize + i) / 48000.0;
                const float s = nomAmp * (singleTone
                    ? static_cast<float>(std::sin(2.0 * std::numbers::pi * 1000.0 * t))
                    : static_cast<float>(
                        0.55 * std::sin(2.0 * std::numbers::pi * 110.0 * t) +
                        0.30 * std::sin(2.0 * std::numbers::pi * 330.0 * t) +
                        0.15 * std::sin(2.0 * std::numbers::pi * 1000.0 * t)));
                left[static_cast<size_t>(i)] = s;
                right[static_cast<size_t>(i)] = s;
            }
            float* ch[2] = {left.data(), right.data()};
            engine.process(ch, 2, kBlockSize, p);
        }
        return engine.getTelemetry().thdPercent;
    };

    const float thdZeroTone = runDrive(0.0f, 1.0f, false, true);
    const float thdHotTone = runDrive(+10.0f, 1.0f, false, true);
    const float thdZeroMix = runDrive(0.0f, 1.0f, false, false);
    const float thdHotMix = runDrive(+10.0f, 1.0f, false, false);
    const float thdDry = runDrive(+10.0f, 0.0f, false, false);
    const float thdBypass = runDrive(+10.0f, 1.0f, true, false);

    EXPECT_TRUE(thdZeroTone < 2.0f);
    EXPECT_TRUE(thdHotTone > thdZeroTone + 5.0f);
    EXPECT_TRUE(thdZeroMix < 2.0f);
    EXPECT_TRUE(thdHotMix > thdZeroMix + 2.0f);
    EXPECT_EQ(thdDry, 0.0f);
    EXPECT_EQ(thdBypass, 0.0f);
}

// =============================================================================
// Suite 2: 3D Saturation Subsystem Tests
// =============================================================================

TEST_CASE(NonlinearDsp, Saturation3d_LevelDependenceAndBassPreservation)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::Saturation3dEngine sat3d;
    sat3d.prepare(96000.0);
    sat3d.configure(package->getSaturation3d(), package->getCalibration(), 96000.0);

    // 1. Bass preservation: below 200 Hz, dynamic delta must remain negligible (< 0.25 dB)
    for (float f : { 40.0f, 80.0f, 120.0f, 180.0f })
    {
        for (float vu : { -24.0f, -12.0f, 0.0f, +6.0f, +12.0f })
        {
            const float attenDb = sat3d.getAttenuationDb(f, vu);
            EXPECT_NEAR(attenDb, 0.0f, 0.25f);
        }
    }

    // 2. High frequency level dependence: attenuation at +6 VU must be significantly larger than at -24 VU
    for (float f : { 10000.0f, 15000.0f, 20000.0f })
    {
        const float attenMinus24 = sat3d.getAttenuationDb(f, -24.0f);
        const float attenZero = sat3d.getAttenuationDb(f, 0.0f);
        const float attenPlus6 = sat3d.getAttenuationDb(f, +6.0f);
        const float attenPlus12 = sat3d.getAttenuationDb(f, +12.0f);

        // Attenuation increases monotonically with level (attenuation is negative dB)
        EXPECT_TRUE(attenZero <= attenMinus24 + 0.01f);
        EXPECT_TRUE(attenPlus6 < attenZero);
        EXPECT_TRUE(attenPlus12 <= attenPlus6);
    }
}

// =============================================================================
// Suite 3: Hysteresis state-space subsystem tests
// =============================================================================

TEST_CASE(NonlinearDsp, HysteresisStateSpace_HarmonicGenerationAndMidpointStability)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::HysteresisEngine hyst;
    hyst.prepare(96000.0);
    hyst.configure(package->getHysteresis(), package->getCalibration(), 96000.0);

    constexpr int N = 8192;
    std::vector<float> input(N);
    std::vector<float> output(N);
    generateSineWave(input, 315.0, 96000.0, 0.8f);
    output = input;

    float* chData[1] = { output.data() };
    hyst.process(chData, 1, N);

    // 1. Output must remain finite with zero NaNs / Infs
    for (int i = 0; i < N; ++i)
    {
        EXPECT_TRUE(std::isfinite(output[i]));
    }

    // 2. Verify odd harmonic generation (3rd harmonic at 945 Hz)
    const double pFund = computeSpectralPowerAt(output.data(), N, 315.0, 96000.0);
    const double p3rd = computeSpectralPowerAt(output.data(), N, 945.0, 96000.0);
    EXPECT_TRUE(pFund > 0.01);
    EXPECT_TRUE(p3rd > 1.0e-7); // Distinct 3rd harmonic present

    // 3. Test midpoint fallback under micro-steps |Delta H| <= 1e-5
    std::vector<float> microStep(512, 1.0e-6f);
    float* microData[1] = { microStep.data() };
    hyst.process(microData, 1, 512);

    for (int i = 0; i < 512; ++i)
    {
        EXPECT_TRUE(std::isfinite(microStep[i]));
        EXPECT_TRUE(std::abs(microStep[i]) < 10.0f);
    }
}

// =============================================================================
// Suite 4: Noise Generator Subsystem Tests
// =============================================================================

TEST_CASE(NonlinearDsp, NoiseGenerator_PsdShapingAndRmsCalibration)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::NoiseGenerator noiseGen;
    noiseGen.prepare(96000.0);
    noiseGen.configure(package->getNoise(), 96000.0);

    constexpr int N = 65536;
    std::vector<float> noiseBuffer(N, 0.0f);
    float* chData[1] = { noiseBuffer.data() };
    noiseGen.processAdd(chData, 1, N);

    // 1. Verify DC mean is virtually zero (< 0.005)
    double sum = 0.0;
    for (int i = 0; i < N; ++i)
    {
        EXPECT_TRUE(std::isfinite(noiseBuffer[i]));
        sum += noiseBuffer[i];
    }
    const float dcMean = static_cast<float>(sum / N);
    EXPECT_NEAR(dcMean, 0.0f, 0.005f);

    // 2. Verify RMS matches preset calibration within +/- 3.5 dB
    const float measuredRms = calculateRms(noiseBuffer.data(), N);
    const float measuredRmsDbfs = 20.0f * std::log10(std::max(1.0e-7f, measuredRms));
    const float targetRmsDbfs = package->getNoise().tapeRmsDbfsL;
    EXPECT_NEAR(measuredRmsDbfs, targetRmsDbfs, 3.5f);
}

// =============================================================================
// Suite 5: Wow & Flutter Subsystem Tests
// =============================================================================

TEST_CASE(NonlinearDsp, WowFlutter_PhysicalBoundsAndModulation)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::WowFlutterEngine wf;
    wf.prepare(48000.0);
    wf.configure(package->getWowFlutter(), 48000.0);
    EXPECT_TRUE(wf.hasMeasuredTrajectory());
    EXPECT_TRUE(wf.getBaseDelaySamples() < static_cast<float>(tapedb::WowFlutterEngine::kDelayCapacity - 8));

    constexpr int N = 8192;
    std::vector<float> buffer(N);
    generateSineWave(buffer, 315.0, 48000.0, 0.5f);

    float* chData[1] = { buffer.data() };
    wf.process(chData, 1, N);

    for (int i = 0; i < N; ++i)
    {
        EXPECT_TRUE(std::isfinite(buffer[i]));
        EXPECT_TRUE(std::abs(buffer[i]) < 2.0f);
    }
}

// =============================================================================
// Suite 6: Full TapeEngine Monolithic Pipeline Tests
// =============================================================================

TEST_CASE(NonlinearDsp, TapeEngine_AllFivePresetsIngestionAndStability)
{
    tapedb::TapeEngine engine;

    for (const char* presetName : kPresetNames)
    {
        juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(presetName));
        EXPECT_TRUE(pkgDir.isDirectory());
        auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
        EXPECT_TRUE(package != nullptr);
        if (!package) continue;

        for (double fs : kStandardSampleRates)
        {
            engine.prepare(tapedb::ProcessConfig{fs, 512, 2});
            engine.loadPreset(*package);
            EXPECT_TRUE(engine.isPresetLoaded());

            // Process blocks across different levels: 0 VU, +6 VU, and +12 VU overdrive
            constexpr int blockSize = 512;
            std::vector<float> left(blockSize);
            std::vector<float> right(blockSize);
            float* channels[2] = { left.data(), right.data() };

            for (float driveDb : { 0.0f, +6.0f, +12.0f })
            {
                const float amp = std::pow(10.0f, driveDb / 20.0f) * 0.2f;
                generateSineWave(left, 1000.0, fs, amp);
                generateSineWave(right, 1000.0, fs, amp);

                tapedb::AudioParams params;
                params.inputGainDb = 0.0f;
                params.outputGainDb = 0.0f;
                params.bypass = false;

                engine.process(channels, 2, blockSize, params);

                for (int i = 0; i < blockSize; ++i)
                {
                    EXPECT_TRUE(std::isfinite(left[i]));
                    EXPECT_TRUE(std::isfinite(right[i]));
                    EXPECT_TRUE(std::abs(left[i]) < 10.0f);
                    EXPECT_TRUE(std::abs(right[i]) < 10.0f);
                }

                const auto telemetry = engine.getTelemetry();
                EXPECT_TRUE(std::isfinite(telemetry.inPeakL));
                EXPECT_TRUE(std::isfinite(telemetry.outPeakL));
                EXPECT_TRUE(std::isfinite(telemetry.thdPercent));
                EXPECT_TRUE(telemetry.thdPercent >= 0.0f);
            }
        }
    }
}

TEST_CASE(NonlinearDsp, TapeEngine_BypassTransparency)
{
    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});

    constexpr int N = 512;
    std::vector<float> left(N);
    std::vector<float> right(N);
    generateSineWave(left, 440.0, 48000.0, 0.5f);
    right = left;

    const std::vector<float> originalLeft = left;
    const std::vector<float> originalRight = right;
    float* channels[2] = { left.data(), right.data() };

    tapedb::AudioParams params;
    params.bypass = true;

    engine.process(channels, 2, N, params);

    for (int i = 0; i < N; ++i)
    {
        EXPECT_NEAR(left[i], originalLeft[i], 1.0e-6f);
        EXPECT_NEAR(right[i], originalRight[i], 1.0e-6f);
    }

    const auto telemetry = engine.getTelemetry();
    EXPECT_EQ(telemetry.thdPercent, 0.0f);
}

TEST_CASE(NonlinearDsp, TapeEngine_AzimuthInterchannelDelaySymmetry)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[1])); // Elektronika 004 (-11.258 us)
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{96000.0, 1024, 2});
    engine.loadPreset(*package);

    // Verify interchannel delay from azimuth filter is set symmetrically
    const float delayUs = engine.getAzimuthFilter().getAzimuthDelayUs();
    EXPECT_NEAR(delayUs, -11.258f, 0.01f);
    EXPECT_FALSE(engine.getAzimuthFilter().isBypassed());
}

TEST_CASE(NonlinearDsp, TapeEngine_DryWetMix)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*package);

    constexpr int N = 512;
    std::vector<float> inL(N), inR(N);
    generateSineWave(inL, 1000.0, 48000.0, 0.5f);
    inR = inL;

    // 1. DryWet = 0.0 (100% dry): Must be bit-exact to clean input
    std::vector<float> procL = inL;
    std::vector<float> procR = inR;
    float* channels[2] = { procL.data(), procR.data() };

    tapedb::AudioParams params;
    params.inputGainDb = 6.0f; // Saturation drive
    params.dryWet = 0.0f;      // 100% dry
    params.noiseEnabled = false;
    params.wowFlutterEnabled = false;

    engine.process(channels, 2, N, params);

    const int latL = engine.getChannelLatencySamples(0);
    const int latR = engine.getChannelLatencySamples(1);
    for (int i = latL; i < N; ++i)
    {
        EXPECT_NEAR(procL[i], inL[i - latL], 1.0e-6f);
    }
    for (int i = latR; i < N; ++i)
    {
        EXPECT_NEAR(procR[i], inR[i - latR], 1.0e-6f);
    }

    // 2. DryWet = 1.0 (100% wet): Processed differs from dry input due to tape drive
    procL = inL;
    procR = inR;
    params.dryWet = 1.0f;
    engine.process(channels, 2, N, params);

    float maxDiff = 0.0f;
    for (int i = 0; i < N; ++i)
    {
        maxDiff = std::max(maxDiff, std::abs(procL[i] - inL[i]));
    }
    EXPECT_TRUE(maxDiff > 0.05f); // Tape processed signal is audibly altered
}

TEST_CASE(NonlinearDsp, TapeEngine_NoiseToggle)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*package);

    constexpr int N = 512;
    std::vector<float> silentL(N, 0.0f);
    std::vector<float> silentR(N, 0.0f);
    float* channels[2] = { silentL.data(), silentR.data() };

    // 1. Noise Disabled: Silent input must yield zero noise
    tapedb::AudioParams params;
    params.noiseEnabled = false;
    params.wowFlutterEnabled = false;

    for (int b = 0; b < 10; ++b)
    {
        std::fill(silentL.begin(), silentL.end(), 0.0f);
        std::fill(silentR.begin(), silentR.end(), 0.0f);
        engine.process(channels, 2, N, params);
    }

    float maxAmpNoiseOff = 0.0f;
    for (int i = 0; i < N; ++i)
    {
        maxAmpNoiseOff = std::max(maxAmpNoiseOff, std::abs(silentL[i]));
    }
    EXPECT_TRUE(maxAmpNoiseOff < 1.0e-5f); // Below -100 dBFS

    // 2. Noise Enabled: Must synthesize calibrated noise floor
    params.noiseEnabled = true;
    for (int b = 0; b < 10; ++b)
    {
        std::fill(silentL.begin(), silentL.end(), 0.0f);
        std::fill(silentR.begin(), silentR.end(), 0.0f);
        engine.process(channels, 2, N, params);
    }

    float maxAmpNoiseOn = 0.0f;
    for (int i = 0; i < N; ++i)
    {
        maxAmpNoiseOn = std::max(maxAmpNoiseOn, std::abs(silentL[i]));
    }
    EXPECT_TRUE(maxAmpNoiseOn > 1.0e-4f); // Calibrated tape hiss present (~ -62 dBFS)
}

TEST_CASE(NonlinearDsp, TapeEngine_MultitrackTransportSync)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    // Two independent engine instances representing two tracks in a multitrack tape project
    tapedb::TapeEngine track1;
    tapedb::TapeEngine track2;
    track1.prepare(tapedb::ProcessConfig{48000.0, 512, 1});
    track2.prepare(tapedb::ProcessConfig{48000.0, 512, 1});
    track1.loadPreset(*package);
    track2.loadPreset(*package);

    constexpr int N = 512;
    std::vector<float> buf1(N), buf2(N);
    generateSineWave(buf1, 1000.0, 48000.0, 0.5f);
    buf2 = buf1;

    float* ch1[1] = { buf1.data() };
    float* ch2[1] = { buf2.data() };

    tapedb::AudioParams params1;
    params1.transportSync = true;
    params1.hostTimeSeconds = 12.345; // Same timeline position across tracks
    params1.noiseEnabled = false;

    tapedb::AudioParams params2 = params1;

    track1.process(ch1, 1, N, params1);
    track2.process(ch2, 1, N, params2);

    // Multitrack transport wow coherence: both tracks must have coherent flutter delay
    for (int i = 0; i < N; ++i)
    {
        EXPECT_NEAR(buf1[i], buf2[i], 1.0e-4f);
    }
}

TEST_CASE(NonlinearDsp, TapeEngine_VuMeterAndRmsBallistics)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*package);

    const float nominal0vu = package->getCalibration().nominal0vuRmsDbfs; // ~ -13.3 dBFS

    constexpr int N = 512;
    std::vector<float> left(N);
    std::vector<float> right(N);

    // Generate 1 kHz sine at 0 VU reference level
    const float amp0vu = std::pow(10.0f, nominal0vu / 20.0f) * 1.41421356f;
    generateSineWave(left, 1000.0, 48000.0, amp0vu);
    right = left;

    float* channels[2] = { left.data(), right.data() };

    // 1. In bypass mode, input at nominal0vu must read exactly 0.0 VU
    tapedb::AudioParams bypassParams;
    bypassParams.bypass = true;
    engine.process(channels, 2, N, bypassParams);

    const auto tBypass = engine.getTelemetry();
    EXPECT_NEAR(tBypass.vuLevelL, 0.0f, 0.1f);
    EXPECT_NEAR(tBypass.vuLevelR, 0.0f, 0.1f);

    // 2. Active circuit: process blocks for ~1000 ms (to allow 300 ms ANSI VU meter ballistics to settle)
    tapedb::AudioParams params;
    params.noiseEnabled = false;

    for (int b = 0; b < 100; ++b)
    {
        generateSineWave(left, 1000.0, 48000.0, amp0vu);
        right = left;
        engine.process(channels, 2, N, params);
    }

    const auto tBaseline = engine.getTelemetry();
    EXPECT_TRUE(tBaseline.inVuL > -0.2f && tBaseline.inVuL < 0.2f);
    EXPECT_TRUE(std::isfinite(tBaseline.outVuL));

    // Now drive input by +3 dB -> VU meter must track and rise by exactly +3 VU
    params.inputGainDb = 3.0f;
    for (int b = 0; b < 100; ++b)
    {
        generateSineWave(left, 1000.0, 48000.0, amp0vu);
        right = left;
        engine.process(channels, 2, N, params);
    }

    const auto tDriven = engine.getTelemetry();
    const float deltaInVu = tDriven.inVuL - tBaseline.inVuL;
    // Output level is profile-dependent; input metering must track gain exactly.
    EXPECT_TRUE(std::isfinite(tDriven.outVuL));
    EXPECT_NEAR(deltaInVu, 3.0f, 0.3f);
}


TEST_CASE(NonlinearDsp, Hysteresis_StateMemoryAndUnityGain)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::HysteresisEngine hyst;
    hyst.prepare(96000.0);
    hyst.configure(package->getHysteresis(), package->getCalibration(), 96000.0);

    // 1. Unity gain at the nominal 0 VU operating level (metrological anchor)
    constexpr int N = 9600;
    std::vector<float> buf(N);
    const float nomAmp = std::pow(10.0f, package->getCalibration().nominal0vuRmsDbfs / 20.0f) * 1.41421356f;
    for (int i = 0; i < N; ++i)
        buf[i] = nomAmp * std::sin(2.0 * 3.14159265358979 * 315.0 * i / 96000.0);
    float* ch[1] = { buf.data() };
    hyst.process(ch, 1, N);
    double sOut = 0;
    for (int i = N / 2; i < N; ++i) { sOut += (double)buf[i] * buf[i]; }
    const double gain = std::sqrt(sOut / (N / 2)) / (nomAmp / 1.41421356);
    EXPECT_NEAR(gain, 1.0, 0.1);

    // 2. Magnetic memory: after a strong positive field pulse, zero input must
    //    produce a nonzero remanent output (a memoryless waveshaper returns 0).
    hyst.reset();
    std::vector<float> pulse(2000, 0.9f);
    float* pc[1] = { pulse.data() };
    hyst.process(pc, 1, 2000);
    std::vector<float> zeros(2000, 0.0f);
    float* zc[1] = { zeros.data() };
    hyst.process(zc, 1, 2000);
    double remanent = 0;
    for (int i = 1000; i < 2000; ++i) remanent += std::abs(zeros[i]);
    remanent /= 1000.0;
    EXPECT_TRUE(remanent > 1.0e-4);

    // 3. DC input must not walk the state into saturation (record AC coupling)
    hyst.reset();
    std::vector<float> dc(96000, 0.05f);
    float* dcch[1] = { dc.data() };
    hyst.process(dcch, 1, 96000);
    double tail = 0;
    for (int i = 90000; i < 96000; ++i) tail += std::abs(dc[i]);
    tail /= 6000.0;
    EXPECT_TRUE(tail < 0.01);
}


TEST_CASE(NonlinearDsp, WowFlutter_MeasuredRmsAndSpeedDriftReproduction)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;
    const auto& wf = package->getWowFlutter();

    tapedb::WowFlutterEngine engine;
    const double fs = 96000.0;
    engine.prepare(fs);
    engine.configure(*package, fs);
    engine.setDepth(1.0f);
    engine.setHostPosition(-1.0, false);

    // 3150 Hz pilot tone, 10 seconds: long enough that the net delay drift
    // dominates the bounded wow-line swing in the mean period estimate.
    const int N = static_cast<int>(10.0 * fs);
    std::vector<float> buf(N);
    const double f0 = 3150.0;
    for (int i = 0; i < N; ++i)
        buf[i] = 0.5f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * f0 * i / fs));
    float* ch[1] = { buf.data() };
    engine.process(ch, 1, N);
    // Positive-going zero crossings with linear interpolation
    std::vector<double> crossings;
    for (int i = 4000; i < N; ++i)
    {
        if (buf[i - 1] < 0.0f && buf[i] >= 0.0f)
        {
            const double frac = static_cast<double>(-buf[i - 1]) / (buf[i] - buf[i - 1]);
            crossings.push_back(static_cast<double>(i - 1) + frac);
        }
    }
    EXPECT_TRUE(crossings.size() > 1000);
    const double T0 = fs / f0;
    double sum = 0.0, sumSq = 0.0;
    size_t cnt = 0;
    for (size_t i = 1; i < crossings.size(); ++i)
    {
        const double rel = (crossings[i] - crossings[i - 1]) / T0 - 1.0;
        sum += rel;
        sumSq += rel * rel;
        ++cnt;
    }
    const double mean = sum / static_cast<double>(cnt);
    const double rms = std::sqrt(sumSq / static_cast<double>(cnt));
    const double expectedRms = wf.totalWfRmsPercentL * 0.01;
    const double expectedDrift = 1.0 - wf.speedRatio;
    std::printf("WF-REPRO rms=%.5f%% (expected %.5f%%) mean=%.6f (expected %.6f)\n",
                rms * 100.0, expectedRms * 100.0, mean, expectedDrift);
    EXPECT_TRUE(rms > 0.4 * expectedRms && rms < 2.0 * expectedRms);
    EXPECT_NEAR(mean, expectedDrift, 0.0003);
}

TEST_CASE(NonlinearDsp, NoiseGenerator_PsdAxisMappingAndInstanceIndependence)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;
    const auto& noise = package->getNoise();
    const double opSR = package->getProfile().operatingSampleRateHz;

    // 1. At a 48 kHz host the shaping filter must follow the measured PSD on the
    //    package frequency axis (not stretch it across the host Nyquist).
    tapedb::NoiseGenerator gen;
    gen.prepare(48000.0);
    gen.configure(*package, 48000.0);
    const auto& taps = gen.getHissFirTaps();
    auto firMag = [&](double f) {
        std::complex<double> h(0, 0);
        for (size_t n = 0; n < taps.size(); ++n)
            h += static_cast<double>(taps[n]) * std::exp(std::complex<double>(0, -2.0 * 3.14159265358979 * f * n / 48000.0));
        return std::abs(h);
    };
    auto psdAt = [&](double f) {
        const double idx = f / (opSR * 0.5) * static_cast<double>(noise.noiseTapeHissPsd.size() - 1);
        const size_t i0 = static_cast<size_t>(std::max(0.0, idx));
        const size_t i1 = std::min(noise.noiseTapeHissPsd.size() - 1, i0 + 1);
        const double fr = idx - static_cast<double>(i0);
        return std::sqrt(std::max(1.0e-20, (1.0 - fr) * static_cast<double>(noise.noiseTapeHissPsd[i0]) + fr * static_cast<double>(noise.noiseTapeHissPsd[i1])));
    };
    // Compare spectral tilt between 1 kHz and 10 kHz (shape, unit-energy normalized)
    const double firTilt = firMag(10000.0) / std::max(1.0e-9, firMag(1000.0));
    const double psdTilt = psdAt(10000.0) / std::max(1.0e-9, psdAt(1000.0));
    std::printf("NOISE-AXIS firTilt=%.4f psdTilt=%.4f\n", firTilt, psdTilt);
    EXPECT_NEAR(firTilt, psdTilt, 0.35 * psdTilt + 0.05);

    // 2. Parallel instances must produce independent (non-identical) noise
    tapedb::NoiseGenerator genA, genB;
    genA.prepare(48000.0);
    genB.prepare(48000.0);
    genA.configure(*package, 48000.0);
    genB.configure(*package, 48000.0);
    std::vector<float> a(4096), b(4096);
    float* pa[1] = { a.data() };
    float* pb[1] = { b.data() };
    genA.processAdd(pa, 1, 4096);
    genB.processAdd(pb, 1, 4096);
    double diff = 0;
    for (int i = 0; i < 4096; ++i) diff += std::abs(a[i] - b[i]);
    EXPECT_TRUE(diff > 1.0e-6);
}

TEST_CASE(NonlinearDsp, TapeEngine_OutputGain_LinearityVerification)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    EXPECT_TRUE(pkgDir.isDirectory());
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*package);

    constexpr int N = 8192;
    std::vector<float> inL(N), inR(N);
    generateSineWave(inL, 1000.0, 48000.0, 0.2f);
    inR = inL;

    auto measureH3H1 = [&](float inDb, float outDb) -> float {
        engine.reset();
        std::vector<float> pL = inL;
        std::vector<float> pR = inR;
        tapedb::AudioParams params;
        params.inputGainDb = inDb;
        params.outputGainDb = outDb;
        params.noiseEnabled = false;
        params.wowFlutterEnabled = false;

        for (int offset = 0; offset < N; offset += 512)
        {
            float* block[2] = { pL.data() + offset, pR.data() + offset };
            engine.process(block, 2, 512, params);
        }

        // Measure H1 and H3 via correlation on last 4096 samples
        const float outLin = std::pow(10.0f, outDb / 20.0f);
        constexpr int analLen = 4096;
        const int start = N - analLen;
        // Quadrature correlation: magnitude is independent of the (constant)
        // plugin latency, so the H3/H1 ratio is valid in any latency mode.
        double f1c = 0.0, f1s = 0.0, f3c = 0.0, f3s = 0.0;
        for (int i = 0; i < analLen; ++i)
        {
            const double w = 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * i / analLen));
            const double s = (pL[start + i] / outLin) * w;
            const double phi1 = 2.0 * std::numbers::pi * 1000.0 * i / 48000.0;
            const double phi3 = 2.0 * std::numbers::pi * 3000.0 * i / 48000.0;
            f1c += s * std::cos(phi1); f1s += s * std::sin(phi1);
            f3c += s * std::cos(phi3); f3s += s * std::sin(phi3);
        }
        const double f1_mag = std::sqrt(f1c * f1c + f1s * f1s);
        const double f3_mag = std::sqrt(f3c * f3c + f3s * f3s);
        return static_cast<float>(f3_mag / std::max(1.0e-9, f1_mag));
    };

    const float h3_base = measureH3H1(0.0f, 0.0f);
    const float h3_in12 = measureH3H1(12.0f, 0.0f);
    const float h3_out12 = measureH3H1(0.0f, 12.0f);

    std::printf("[Linearty Check] H3/H1 (in=0, out=0): %.6f\n", h3_base);
    std::printf("[Linearty Check] H3/H1 (in=+12, out=0): %.6f\n", h3_in12);
    std::printf("[Linearty Check] H3/H1 (in=0, out=+12): %.6f\n", h3_out12);

    // Input gain +12 dB MUST increase harmonic distortion significantly
    EXPECT_TRUE(h3_in12 > h3_base * 1.5f);

    // Output gain +12 dB MUST NOT increase harmonic distortion (strictly linear post-gain)
    EXPECT_NEAR(h3_out12, h3_base, 1.0e-4f);
}


TEST_CASE(NonlinearDsp, FixedLatency_ConstantAndImpulseAligned)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*package);

    int expectedLat = engine.getLatencySamples();
    EXPECT_TRUE(expectedLat > 0);

    // Latency must be identical across W&F / bypass / dry-wet toggles
    const int N = 4096;
    std::vector<float> l(N), r(N);
    struct Cfg { bool wf; bool bypass; float dw; };
    const Cfg cfgs[] = { {true,false,1.0f}, {false,false,1.0f}, {true,true,1.0f},
                         {false,true,0.5f}, {true,false,0.0f} };
    for (const auto& c : cfgs)
    {
        tapedb::AudioParams p;
        p.fixedLatency = true;
        p.wowFlutterEnabled = c.wf;
        p.bypass = c.bypass;
        p.dryWet = c.dw;
        p.noiseEnabled = false;
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        engine.reset();
        for (int offset = 0; offset < N; offset += 512)
        {
            float* block[2] = {l.data() + offset, r.data() + offset};
            engine.process(block, 2, 512, p);
        }
        EXPECT_EQ(engine.getLatencySamples(), expectedLat);
        EXPECT_EQ(engine.getChannelLatencySamples(0), expectedLat);
        EXPECT_EQ(engine.getChannelLatencySamples(1), expectedLat);
    }

    // Use the minimum-phase mastering path for an exact sample-alignment check.
    tapedb::AudioParams p;
    p.fixedLatency = true;
    p.noiseEnabled = false;
    p.wowFlutterEnabled = false;
    engine.setFlattestChannelLinear(true);
    engine.reset();
    expectedLat = engine.getLatencySamples();
    std::fill(l.begin(), l.end(), 0.0f);
    std::fill(r.begin(), r.end(), 0.0f);
    l[0] = 1.0f; r[0] = 1.0f;
    for (int offset = 0; offset < N; offset += 512)
    {
        float* block[2] = {l.data() + offset, r.data() + offset};
        engine.process(block, 2, 512, p);
    }
    int peakIdx = 0;
    float peakVal = 0.0f;
    for (int i = 0; i < N; ++i)
        if (std::abs(l[i]) > peakVal) { peakVal = std::abs(l[i]); peakIdx = i; }
    std::printf("FIXED-LAT impulse peak at %d (reported %d)\n", peakIdx, expectedLat);
    EXPECT_NEAR(peakIdx, expectedLat, 1);

    // Bypass keeps the same alignment (delayed dry passthrough)
    engine.reset();
    std::fill(l.begin(), l.end(), 0.0f);
    std::fill(r.begin(), r.end(), 0.0f);
    l[0] = 1.0f; r[0] = 1.0f;
    p.bypass = true;
    for (int offset = 0; offset < N; offset += 512)
    {
        float* block[2] = {l.data() + offset, r.data() + offset};
        engine.process(block, 2, 512, p);
    }
    peakIdx = 0; peakVal = 0.0f;
    for (int i = 0; i < N; ++i)
        if (std::abs(l[i]) > peakVal) { peakVal = std::abs(l[i]); peakIdx = i; }
    EXPECT_NEAR(peakIdx, expectedLat, 1);
    EXPECT_NEAR(l[expectedLat], 1.0f, 1.0e-6f);
}

TEST_CASE(NonlinearDsp, FixedLatency_NoDriftNoSplicesLongRun)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0]));
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    const double fs = 48000.0;
    engine.prepare(tapedb::ProcessConfig{fs, 512, 2});
    engine.loadPreset(*package);

    tapedb::AudioParams p;
    p.fixedLatency = true;
    p.noiseEnabled = false;
    p.wowFlutterEnabled = true;
    p.transportSync = false;

    // 70 seconds of 1 kHz sine; track instantaneous period via zero crossings
    const int total = static_cast<int>(70.0 * fs);
    const int B = 512;
    std::vector<float> l(B), r(B);
    float* ch[2] = { l.data(), r.data() };
    std::vector<double> zc;
    int phaseIdx = 0;
    double prevSample = 0.0f;
    for (int off = 0; off < total; off += B)
    {
        for (int i = 0; i < B; ++i)
        {
            l[i] = 0.3f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 1000.0 * phaseIdx / fs));
            r[i] = l[i];
            ++phaseIdx;
        }
        engine.process(ch, 2, B, p);
        for (int i = 0; i < B; ++i)
        {
            const double cur = l[i];
            if (prevSample < 0.0 && cur >= 0.0 && off + i > static_cast<int>(0.5 * fs))
                zc.push_back(static_cast<double>(off + i - 1) + (-prevSample) / (cur - prevSample));
            prevSample = cur;
        }
    }
    const double T0 = fs / 1000.0;
    double maxJump = 0.0, sum = 0.0, maxJumpAt = 0.0;
    size_t cnt = 0;
    for (size_t i = 1; i < zc.size(); ++i)
    {
        const double rel = (zc[i] - zc[i - 1]) / T0 - 1.0;
        sum += rel;
        ++cnt;
        if (i > 1)
        {
            const double prevRel = (zc[i - 1] - zc[i - 2]) / T0 - 1.0;
            const double jump = std::abs(rel - prevRel);
            if (jump > maxJump) { maxJump = jump; maxJumpAt = zc[i] / fs; }
        }
    }
    const double mean = sum / static_cast<double>(cnt);
    const double expectedDrift = 1.0 - package->getWowFlutter().speedRatio;
    std::printf("FIXED-LONGRUN maxPeriodJump=%.5f at %.3fs meanDrift=%.6f (expected %.6f)\n", maxJump, maxJumpAt, mean, expectedDrift);
    const double jumpLimit = engine.getWowFlutterEngine().hasMeasuredTrajectory() ? 0.003 : 0.002;
    EXPECT_TRUE(maxJump < jumpLimit);
    EXPECT_NEAR(mean, expectedDrift, 0.0003);
}

TEST_CASE(NonlinearDsp, Dispersion_MagnitudeFlatness)
{
    tapedb::TapeDispersionFilter filter;
    const double fs = 48000.0;
    filter.prepare(fs);

    tapedb::HeadBumpSpec bump;
    bump.hasBump = true;
    bump.centerFrequencyHz = 85.0f;
    bump.qFactor = 0.7f;
    filter.configure(bump, 22000.0f, 22000.0f, fs);

    const double testFreqs[] = { 30.0, 80.0, 250.0, 1000.0, 5000.0, 10000.0, 15000.0, 20000.0 };
    for (double f : testFreqs)
    {
        filter.reset();
        const int settle = 4800;
        const int measure = 48000;
        const int total = settle + measure;
        std::vector<float> bufL(total), bufR(total);
        generateSineWave(bufL, f, fs, 0.5f);
        bufR = bufL;

        float* ch[2] = { bufL.data(), bufR.data() };
        filter.process(ch, 2, total, true);

        // Exact integer number of cycles in 48000 samples (1.0 sec)
        const float rmsIn = 0.5f / 1.41421356f;
        const float rmsOutL = calculateRms(bufL.data() + settle, measure);
        const float rmsOutR = calculateRms(bufR.data() + settle, measure);

        const float ratioL = rmsOutL / rmsIn;
        const float ratioR = rmsOutR / rmsIn;

        EXPECT_NEAR(ratioL, 1.0f, 0.001f);
        EXPECT_NEAR(ratioR, 1.0f, 0.001f);
    }
}

TEST_CASE(NonlinearDsp, Dispersion_CrestFactorReduction)
{
    tapedb::TapeDispersionFilter filter;
    const double fs = 48000.0;
    filter.prepare(fs);

    tapedb::HeadBumpSpec bump;
    bump.hasBump = true;
    bump.centerFrequencyHz = 85.0f;
    bump.qFactor = 0.7f;
    filter.configure(bump, 22000.0f, 22000.0f, fs);

    // Single unit Dirac delta impulse
    const int N = 512;
    std::vector<float> bufL(N, 0.0f);
    bufL[10] = 1.0f; // Single spike
    std::vector<float> bufR = bufL;

    float* ch[2] = { bufL.data(), bufR.data() };
    filter.process(ch, 2, N, true);

    // Peak amplitude of dispersed impulse should be substantially lower than 1.0
    float peakL = 0.0f;
    double energyOut = 0.0;
    for (int i = 0; i < N; ++i)
    {
        peakL = std::max(peakL, std::abs(bufL[i]));
        energyOut += bufL[i] * bufL[i];
    }

    // Peak must decrease (crest factor smeared)
    EXPECT_TRUE(peakL < 0.90f);
    // Total energy must be conserved within 0.1%
    EXPECT_NEAR(energyOut, 1.0, 0.01);

    // Test bypass bit-exactness
    std::vector<float> bypassBuf(N, 0.0f);
    bypassBuf[10] = 1.0f;
    float* bch[1] = { bypassBuf.data() };
    filter.process(bch, 1, N, false);
    EXPECT_NEAR(bypassBuf[10], 1.0f, 1e-6f);
    EXPECT_NEAR(bypassBuf[11], 0.0f, 1e-6f);
}

TEST_CASE(NonlinearDsp, SlewRateLimiter_TransparencyAndLimiting)
{
    tapedb::TapeSlewRateLimiter limiter;
    const double fs = 48000.0;
    limiter.prepare(fs);

    // Configure with typical 20 kHz cutoff, -13 dBFS 0VU, +7 VU MOL
    limiter.configure(20000.0f, 20000.0f, -13.3f, 7.3f, true, fs);
    EXPECT_TRUE(limiter.isConfigured());

    // 1. Normal musical signal (1 kHz sine at 0 VU reference = ~0.30 peak)
    // Slew rate is well below threshold -> must be strictly bit-exact transparent
    const int N = 1024;
    std::vector<float> sineL(N);
    generateSineWave(sineL, 1000.0, fs, 0.30f);
    std::vector<float> sineOrig = sineL;

    float* ch[1] = { sineL.data() };
    limiter.process(ch, 1, N, true);

    float maxDiff = 0.0f;
    for (int i = 0; i < N; ++i)
    {
        maxDiff = std::max(maxDiff, std::abs(sineL[i] - sineOrig[i]));
    }
    EXPECT_TRUE(maxDiff < 1e-6f); // Bit-exact transparent on standard audio!

    // 2. Ultrasonic extreme square wave (jump from -1.0 to +1.0)
    std::vector<float> sqL(N);
    for (int i = 0; i < N; ++i)
    {
        sqL[i] = (i % 64 < 32) ? 1.0f : -1.0f;
    }

    float* sqCh[1] = { sqL.data() };
    limiter.process(sqCh, 1, N, true);

    // Check that consecutive sample deltas do not exceed DeltaMax + epsilon
    const float deltaMax = limiter.getDeltaMaxL();
    float maxObservedDelta = 0.0f;
    for (int i = 1; i < N; ++i)
    {
        const float d = std::abs(sqL[i] - sqL[i - 1]);
        maxObservedDelta = std::max(maxObservedDelta, d);
    }
    EXPECT_TRUE(maxObservedDelta <= deltaMax + 1e-4f);

    // 3. Bypass bit-exactness
    std::vector<float> sqBypass = sqL;
    float* bCh[1] = { sqBypass.data() };
    limiter.process(bCh, 1, N, false);
    for (int i = 0; i < N; ++i)
    {
        EXPECT_NEAR(sqBypass[i], sqL[i], 1e-6f);
    }
}

TEST_CASE(NonlinearDsp, TapeEngine_PhysicsTogglesIntegration)
{
    const juce::File docDir = getDocumentsDir();
    const juce::File pkgDir = docDir.getChildFile(kPresetNames[0]);
    if (!pkgDir.isDirectory())
    {
        std::cout << "[SKIPPED] Preset directory not found: " << pkgDir.getFullPathName() << std::endl;
        return;
    }

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    const double fs = 48000.0;
    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{fs, 512, 2});
    engine.loadPreset(*package);

    EXPECT_EQ(engine.getDispersionFilter().isConfigured(), !engine.getLinearMasterFir().isUsingMeasuredIr());
    EXPECT_TRUE(engine.getSlewRateLimiter().isConfigured());

    const int N = 512;
    std::vector<float> l(N, 0.0f), r(N, 0.0f);
    generateSineWave(l, 1000.0, fs, 0.5f);
    r = l;
    float* ch[2] = { l.data(), r.data() };

    tapedb::AudioParams p;
    p.phaseDispersion = true;
    p.slewRateLimiter = true;
    p.noiseEnabled = false;

    // Process with physics on
    p.phaseDispersion = true;
    p.slewRateLimiter = true;
    p.azimuthEnabled = true;
    p.noiseEnabled = false;

    // Process with physics on
    engine.process(ch, 2, N, p);

    for (int i = 0; i < N; ++i)
    {
        EXPECT_FALSE(std::isnan(l[i]));
        EXPECT_FALSE(std::isinf(l[i]));
        EXPECT_FALSE(std::isnan(r[i]));
        EXPECT_FALSE(std::isinf(r[i]));
    }

    // Process with physics off
    p.phaseDispersion = false;
    p.slewRateLimiter = false;
    p.azimuthEnabled = false;
    engine.process(ch, 2, N, p);

    for (int i = 0; i < N; ++i)
    {
        EXPECT_FALSE(std::isnan(l[i]));
        EXPECT_FALSE(std::isinf(l[i]));
        EXPECT_FALSE(std::isnan(r[i]));
        EXPECT_FALSE(std::isinf(r[i]));
    }
}

TEST_CASE(NonlinearDsp, Azimuth_ToggleEnableDisable)
{
    tapedb::AzimuthAllpass azimuth;
    const double fs = 96000.0;
    azimuth.prepare(fs);
    azimuth.setAzimuthDelayUs(-15.695f); // ~1.5 samples delay difference
    EXPECT_FALSE(azimuth.isBypassed());
    EXPECT_TRUE(azimuth.getBaseDelaySamples() >= 1);

    const int N = 1024;
    std::vector<float> l(N), r(N);
    generateSineWave(l, 10000.0, fs, 0.5f);
    r = l; // Perfectly identical in phase

    // 1. Process with enabled = true
    float* ch[2] = { l.data(), r.data() };
    azimuth.process(ch, 2, N, true);

    // Left and Right must differ in phase due to azimuth tilt
    float maxDiffEnabled = 0.0f;
    for (int i = 64; i < N; ++i)
    {
        maxDiffEnabled = std::max(maxDiffEnabled, std::abs(l[i] - r[i]));
    }
    EXPECT_TRUE(maxDiffEnabled > 0.05f); // Non-zero phase skew detected!

    // 2. Process with enabled = false
    generateSineWave(l, 10000.0, fs, 0.5f);
    r = l;
    azimuth.process(ch, 2, N, false);

    // Left and Right must be strictly identical in phase (zero azimuth skew)!
    float maxDiffDisabled = 0.0f;
    for (int i = 64; i < N; ++i)
    {
        maxDiffDisabled = std::max(maxDiffDisabled, std::abs(l[i] - r[i]));
    }
    EXPECT_TRUE(maxDiffDisabled < 1e-6f); // Bit-exact zero skew!
}

TEST_CASE(NonlinearDsp, TapeEngine_InputMetering_PreGainRawAndPostGainVu)
{
    tapedb::TapeEngine engine;
    const double fs = 48000.0;
    engine.prepare(tapedb::ProcessConfig{fs, 512, 2});

    const juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    if (!pkgDir.isDirectory()) return;
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    engine.loadPreset(*package);

    constexpr int N = 512;
    std::vector<float> l(N), r(N);
    // Generate -20 dBFS 1 kHz sine (amplitude 0.1)
    generateSineWave(l, 1000.0, fs, 0.1f);
    r = l;
    float* ch[2] = { l.data(), r.data() };

    tapedb::AudioParams p;
    p.inputGainDb = 12.0f; // Boost by +12 dB
    p.noiseEnabled = false;
    p.wowFlutterEnabled = false;

    // Run 150 blocks (~1.6 seconds) to let 300 ms VU ballistic integrator settle to steady state (>99.5%)
    for (int block = 0; block < 150; ++block)
    {
        generateSineWave(l, 1000.0, fs, 0.1f);
        r = l;
        engine.process(ch, 2, N, p);
    }

    const auto tel = engine.getTelemetry();

    // 1. Raw incoming inPeak and inRms must be PRE-GAIN (-20 dBFS / -23 dBFS ± 0.5 dB)
    EXPECT_NEAR(tel.inPeakL, -20.0f, 0.5f);
    EXPECT_NEAR(tel.inPeakR, -20.0f, 0.5f);
    EXPECT_NEAR(tel.inRmsL, -23.17f, 0.6f);

    // 2. inVuPeak must reflect POST-GAIN (-20 dBFS + 12 dB = -8 dBFS ± 0.5 dB)
    EXPECT_NEAR(tel.inVuPeak, -8.0f, 0.5f);
    EXPECT_NEAR(tel.inVuPeak - tel.inPeakL, 12.0f, 0.5f);

    // 3. inVuL must reflect POST-GAIN signal drive relative to 0 VU nominal reference
    const float expectedVu = tel.inRmsL + 12.0f - engine.getNominal0vuRmsDbfs();
    EXPECT_NEAR(tel.inVuL, expectedVu, 0.5f);
}

TEST_CASE(NonlinearDsp, LinearMasterFir_FlattestChannelSymmetry)
{
    const juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    if (!pkgDir.isDirectory())
    {
        std::cout << "[SKIPPED] Preset directory not found: " << pkgDir.getFullPathName() << std::endl;
        return;
    }

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package->hasGroundTruthCurves());

    tapedb::LinearMasterFir fir;
    const double fs = 48000.0;
    fir.prepare(fs, 512, 2);

    // 1. Load preset with useFlattestChannel = false (Asymmetric stereo mode)
    fir.loadFromPackage(*package, false);
    EXPECT_FALSE(fir.isFlattestChannelMode());

    constexpr int N = 2048;
    std::vector<float> inL(N, 0.0f), inR(N, 0.0f);
    inL[0] = 1.0f; // Unit impulse
    inR[0] = 1.0f; // Unit impulse

    for (int offset = 0; offset < N; offset += 512)
    {
        float* block[2] = {inL.data() + offset, inR.data() + offset};
        fir.process(block, 2, 512);
    }

    // Physical machine has different L and R curves, so impulse responses must differ
    float maxDiffAsym = 0.0f;
    for (int i = 0; i < N; ++i)
    {
        maxDiffAsym = std::max(maxDiffAsym, std::abs(inL[i] - inR[i]));
    }
    EXPECT_TRUE(maxDiffAsym > 1.0e-3f); // Noticeable asymmetric response from real measurement

    // 2. Switch to flattest channel mode (Symmetric mastering mode)
    fir.setFlattestChannelMode(true);
    EXPECT_TRUE(fir.isFlattestChannelMode());

    // Reset impulse
    std::fill(inL.begin(), inL.end(), 0.0f);
    std::fill(inR.begin(), inR.end(), 0.0f);
    inL[0] = 1.0f;
    inR[0] = 1.0f;

    // Reset FIR history state
    fir.reset();
    for (int offset = 0; offset < N; offset += 512)
    {
        float* block[2] = {inL.data() + offset, inR.data() + offset};
        fir.process(block, 2, 512);
    }

    // In flattest mode, L and R FIR taps are synthesized from the identical flattest channel
    float maxDiffFlat = 0.0f;
    for (int i = 0; i < N; ++i)
    {
        maxDiffFlat = std::max(maxDiffFlat, std::abs(inL[i] - inR[i]));
    }
    EXPECT_NEAR(maxDiffFlat, 0.0f, 1.0e-6f); // Bit-exact symmetry!

    // 3. Verify TapeEngine flattest channel mode toggle propagation
    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{fs, 512, 2});
    engine.loadPreset(*package, false);
    EXPECT_FALSE(engine.isFlattestChannelLinear());
    engine.setFlattestChannelLinear(true);
    EXPECT_TRUE(engine.isFlattestChannelLinear());
    engine.setFlattestChannelLinear(false);
    EXPECT_FALSE(engine.isFlattestChannelLinear());
}

TEST_CASE(NonlinearDsp, TapeHissSurvivesTransportModulation)
{
    auto multifrequency = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8("Technics_RS-4_TDK-FE_Type_I.tapedb")));
    EXPECT_TRUE(multifrequency != nullptr);
    if (multifrequency)
    {
        tapedb::HysteresisEngine bank;
        bank.prepare(48000.0, 512, 2);
        bank.loadFromPackage(*multifrequency);
    }

    auto package = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0])));
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::NoiseGenerator noise;
    noise.prepare(48000.0, 512, 2);
    noise.loadFromPackage(*package);
    noise.setElectronicsEnabled(false);
    noise.setHissEnabled(true);
    tapedb::WowFlutterEngine wf;
    wf.prepare(48000.0, 512, 2);
    wf.configure(package->getWowFlutter(), 48000.0);
    wf.setFixedLatency(true);

    tapedb::VolterraSpec volterraSpec;
    volterraSpec.sourceSampleRateHz = 96000.0;
    volterraSpec.maxFrequencyHz = 20000.0f;
    volterraSpec.h2Left = {0.0f};
    volterraSpec.h2Right = {0.0f};
    volterraSpec.h3Left = {0.0f};
    volterraSpec.h3Right = {0.0f};
    tapedb::VolterraEngine volterra;
    volterra.prepare(48000.0, 512);
    volterra.configure(volterraSpec);

    tapedb::ThdEstimator thd;
    thd.prepare(48000.0);

    constexpr int blocks = 94;
    constexpr int blockSize = 512;
    std::vector<float> left(blockSize), right(blockSize);
    float* channels[2] = {left.data(), right.data()};
    double tailEnergy = 0.0;
    for (int block = 0; block < blocks; ++block)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const double t = static_cast<double>(block * blockSize + i) / 48000.0;
            left[i] = right[i] = static_cast<float>(0.1 * std::sin(2.0 * std::numbers::pi * 1000.0 * t));
        }
        volterra.process(channels, 2, blockSize);
        thd.process(left.data(), right.data(), left.data(), right.data(), blockSize);
        noise.processAddHiss(channels, 2, blockSize);
        wf.setHostPosition(static_cast<double>(block * blockSize) / 48000.0, true);
        wf.process(channels, 2, blockSize);
        if (block >= 80)
            for (float sample : left) tailEnergy += static_cast<double>(sample) * sample;
    }
    const float tailRms = std::sqrt(static_cast<float>(tailEnergy / ((blocks - 80) * blockSize)));
    std::printf("HISS+WF tail rms=%.6f\n", tailRms);
    EXPECT_TRUE(tailRms > 0.05f);
}

TEST_CASE(NonlinearDsp, WowFlutterFallsBackWithoutMeasuredTrajectory)
{
    tapedb::WowFlutterSpec spec;
    spec.totalWfRmsPercentL = spec.totalWfRmsPercentR = 0.2f;
    spec.wowRmsPercentL = spec.wowRmsPercentR = 0.1f;
    spec.flutterRmsPercentL = spec.flutterRmsPercentR = 0.1f;
    spec.wowFlutterPsd.assign(4096, -20.0f);
    tapedb::WowFlutterEngine engine;
    engine.prepare(48000.0, 512, 2);
    engine.configure(spec, 48000.0);
    EXPECT_FALSE(engine.hasMeasuredTrajectory());
    std::vector<float> left(512), right(512);
    generateSineWave(left, 1000.0, 48000.0, 0.2f);
    right = left;
    engine.process(left.data(), right.data(), 512);
    for (float sample : left) EXPECT_TRUE(std::isfinite(sample));
}

TEST_CASE(NonlinearDsp, NoiseFallsBackWhenChannelProvenanceIsMissing)
{
    tapedb::NoiseSpec spec;
    spec.provenance = "synthetic_fallback";
    spec.noiseTapeHissPsd = {1.0f, 1.0f};
    spec.noiseTapeHissPsdL = {1.0f, 4.0f};
    spec.noiseTapeHissPsdR = {4.0f, 1.0f};
    tapedb::NoiseGenerator noise;
    noise.prepare(48000.0, 512, 2);
    noise.configure(spec, 48000.0);
    const auto& left = noise.getHissFirTaps(0);
    const auto& right = noise.getHissFirTaps(1);
    for (size_t i = 0; i < left.size(); ++i)
        EXPECT_NEAR(left[i], right[i], 1.0e-7f);
}

TEST_CASE(NonlinearDsp, MultiFrequencyHysteresisUsesMeasuredBlocks)
{
    auto package = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8("Technics_RS-4_TDK-FE_Type_I.tapedb")));
    EXPECT_TRUE(package != nullptr);
    if (!package) return;
    EXPECT_TRUE(package->getHysteresis().multiFrequencyAvailable);
    EXPECT_EQ(package->getHysteresis().frequencyModels.size(), static_cast<size_t>(4));

    tapedb::HysteresisEngine hyst;
    hyst.prepare(48000.0, 512, 2);
    hyst.loadFromPackage(*package);
    EXPECT_TRUE(hyst.hasMultiFrequencyModel());
    hyst.setFundamental(30.0f, 315.0f);
    EXPECT_NEAR(hyst.getActiveFrequency(0), 30.0f, 0.01f);
    EXPECT_NEAR(hyst.getActiveFrequency(1), 315.0f, 0.01f);
    hyst.setFundamental(1000.0f, 1000.0f);
    EXPECT_NEAR(hyst.getActiveFrequency(0), 315.0f, 0.01f);

    constexpr int N = 4096;
    std::vector<float> left(N), right(N);
    generateSineWave(left, 100.0, 48000.0, 0.2f);
    right = left;
    hyst.process(left.data(), right.data(), N);
    for (float sample : left) EXPECT_TRUE(std::isfinite(sample));
    for (float sample : right) EXPECT_TRUE(std::isfinite(sample));

    auto single = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0])));
    EXPECT_TRUE(single != nullptr);
    if (!single) return;
    EXPECT_FALSE(single->getHysteresis().multiFrequencyAvailable);
    tapedb::HysteresisEngine fallback;
    fallback.prepare(48000.0, 512, 2);
    fallback.loadFromPackage(*single);
    EXPECT_FALSE(fallback.hasMultiFrequencyModel());
}

TEST_CASE(NonlinearDsp, MultiFrequencyHysteresisBlendsFrequencySlices)
{
    auto package = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8("Technics_RS-4_TDK-FE_Type_I.tapedb")));
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::HysteresisEngine hyst;
    hyst.prepare(48000.0, 512, 2);
    hyst.loadFromPackage(*package);
    hyst.setFundamental(30.0f, 30.0f);
    const float msLow = hyst.getMMax(0);
    hyst.setFundamental(100.0f, 100.0f);
    const float msHigh = hyst.getMMax(0);
    EXPECT_TRUE(std::abs(msHigh - msLow) > 10000.0f);

    const float boundary = std::sqrt(30.0f * 100.0f);
    hyst.setFundamental(boundary * 0.9999f, boundary * 0.9999f);
    const float before = hyst.getMMax(0);
    hyst.setFundamental(boundary * 1.0001f, boundary * 1.0001f);
    const float after = hyst.getMMax(0);
    EXPECT_TRUE(std::abs(after - before) < 30.0f);
    EXPECT_NEAR(0.5f * (before + after), 0.5f * (msLow + msHigh), 10.0f);

    hyst.reset();
    std::vector<float> constant(4096, 0.05f);
    hyst.setFundamental(30.0f, 30.0f);
    hyst.process(constant.data(), nullptr, static_cast<int>(constant.size()));
    std::fill(constant.begin(), constant.end(), 0.05f);
    hyst.setFundamental(boundary * 0.9999f, boundary * 0.9999f);
    hyst.process(constant.data(), nullptr, 64);
    const float outputBefore = constant[63];
    std::fill(constant.begin(), constant.end(), 0.05f);
    hyst.setFundamental(boundary * 1.0001f, boundary * 1.0001f);
    hyst.process(constant.data(), nullptr, 64);
    EXPECT_TRUE(std::abs(constant[63] - outputBefore) < 1.0e-3f);

    constexpr int N = 4096;
    std::vector<float> left(N), right(N);
    generateSineWave(left, boundary, 48000.0, 0.2f);
    right = left;
    hyst.process(left.data(), right.data(), N);
    for (float sample : left) EXPECT_TRUE(std::isfinite(sample));
    for (float sample : right) EXPECT_TRUE(std::isfinite(sample));
}

TEST_CASE(NonlinearDsp, MasterModeHasIdenticalChannels)
{
    auto package = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0])));
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    constexpr int blocks = 16;
    constexpr int blockSize = 512;
    std::vector<float> preciseL(blocks * blockSize), preciseR(blocks * blockSize);
    std::vector<float> masterL(blocks * blockSize), masterR(blocks * blockSize);
    for (int block = 0; block < blocks; ++block)
    {
        std::vector<float> l(blockSize), r(blockSize);
        generateSineWave(l, 1000.0, 48000.0, 0.2f);
        r = l;
        std::copy(l.begin(), l.end(), preciseL.begin() + block * blockSize);
        std::copy(r.begin(), r.end(), preciseR.begin() + block * blockSize);
        std::copy(l.begin(), l.end(), masterL.begin() + block * blockSize);
        std::copy(r.begin(), r.end(), masterR.begin() + block * blockSize);
    }

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, blockSize, 2});
    engine.loadPreset(*package, false);
    tapedb::AudioParams precise;
    precise.noiseEnabled = true;
    precise.wowFlutterEnabled = true;
    for (int offset = 0; offset < blocks * blockSize; offset += blockSize)
    {
        float* pch[2] = {preciseL.data() + offset, preciseR.data() + offset};
        engine.process(pch, 2, blockSize, precise);
    }
    float preciseDifference = 0.0f;
    for (size_t i = 0; i < preciseL.size(); ++i)
        preciseDifference = std::max(preciseDifference, std::abs(preciseL[i] - preciseR[i]));
    EXPECT_TRUE(preciseDifference > 1.0e-5f);

    engine.reset();
    tapedb::AudioParams master = precise;
    master.masterMode = true;
    for (int offset = 0; offset < blocks * blockSize; offset += blockSize)
    {
        float* mch[2] = {masterL.data() + offset, masterR.data() + offset};
        engine.process(mch, 2, blockSize, master);
    }
    float masterDifference = 0.0f;
    for (size_t i = 0; i < masterL.size(); ++i)
        masterDifference = std::max(masterDifference, std::abs(masterL[i] - masterR[i]));
    EXPECT_NEAR(masterDifference, 0.0f, 1.0e-6f);
}

TEST_CASE(NonlinearDsp, VolterraEngine_OlaBlockIndependence)
{
    tapedb::VolterraSpec spec;
    spec.sourceSampleRateHz = 48000.0;
    spec.maxFrequencyHz = 1000.0f;
    spec.h2Left = {0.10f, 0.05f};
    spec.h2Right = {0.20f, 0.10f};
    spec.h3Left = {0.04f, 0.02f};
    spec.h3Right = {0.08f, 0.04f};

    tapedb::VolterraEngine whole;
    whole.prepare(48000.0, 512);
    whole.configure(spec);
    EXPECT_TRUE(whole.isConfigured());
    EXPECT_EQ(whole.getOversamplingFactor(), 1);

    tapedb::VolterraEngine chunked;
    chunked.prepare(48000.0, 257);
    chunked.configure(spec);

    constexpr int N = 512;
    std::vector<float> l1(N, 0.5f), r1(N, 0.5f), l2(N, 0.5f), r2(N, 0.5f);
    whole.process(l1.data(), r1.data(), N);
    for (int offset = 0; offset < N; offset += 257)
    {
        const int count = std::min(257, N - offset);
        chunked.process(l2.data() + offset, r2.data() + offset, count);
    }
    for (int i = 0; i < N; ++i)
    {
        EXPECT_NEAR(l1[0], 0.53f, 1.0e-5f);
        EXPECT_NEAR(r1[0], 0.56f, 1.0e-5f);
        if (i > 0)
        {
            EXPECT_NEAR(l1[i], 0.545f, 1.0e-5f);
            EXPECT_NEAR(r1[i], 0.59f, 1.0e-5f);
        }
        EXPECT_NEAR(l2[i], l1[i], 1.0e-5f);
        EXPECT_NEAR(r2[i], r1[i], 1.0e-5f);
    }
}

TEST_CASE(NonlinearDsp, VolterraMasterModeUsesCommonChannel)
{
    tapedb::VolterraSpec spec;
    spec.sourceSampleRateHz = 48000.0;
    spec.maxFrequencyHz = 1000.0f;
    spec.h2Left = {0.10f};
    spec.h2Right = {0.20f};
    spec.h3Left = {0.04f};
    spec.h3Right = {0.08f};
    tapedb::VolterraEngine engine;
    engine.prepare(48000.0, 512);
    engine.configure(spec);
    std::vector<float> left(512, 0.5f), right(512, 0.5f);
    engine.process(left.data(), right.data(), 512);
    EXPECT_TRUE(std::abs(left[0] - right[0]) > 0.01f);
    engine.setMasterMode(true);
    engine.reset();
    std::fill(left.begin(), left.end(), 0.5f);
    std::fill(right.begin(), right.end(), 0.5f);
    engine.process(left.data(), right.data(), 512);
    EXPECT_NEAR(left[0], right[0], 1.0e-6f);
}

TEST_CASE(NonlinearDsp, ProfileSpecificChannelDataIsConsumed)
{
    auto ampex = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8("Электроника-004_Ampex_457.tapedb")));
    EXPECT_TRUE(ampex != nullptr);
    if (!ampex) return;
    EXPECT_TRUE(ampex->getHysteresis().hasRightChannel);
    EXPECT_EQ(ampex->getWallaceFirTapsR().size(), static_cast<size_t>(128));
    tapedb::WallaceLinearFilter wallace;
    wallace.prepare(48000.0, 512, 2);
    wallace.loadFromPackage(*ampex);
    const auto& wallaceL = wallace.getTapsVector(0);
    const auto& wallaceR = wallace.getTapsVector(1);
    float wallaceDifference = 0.0f;
    for (size_t i = 0; i < wallaceL.size(); ++i)
        wallaceDifference = std::max(wallaceDifference, std::abs(wallaceL[i] - wallaceR[i]));
    EXPECT_TRUE(wallaceDifference > 1.0e-6f);

    tapedb::HysteresisEngine hysteresis;
    hysteresis.prepare(48000.0, 512, 2);
    hysteresis.loadFromPackage(*ampex);
    constexpr int N = 4096;
    std::vector<float> left(N), right(N);
    generateSineWave(left, 315.0, 48000.0, 0.2f);
    right = left;
    hysteresis.process(left.data(), right.data(), N);
    float maxDifference = 0.0f;
    for (int i = 0; i < N; ++i)
        maxDifference = std::max(maxDifference, std::abs(left[i] - right[i]));
    EXPECT_TRUE(maxDifference > 1.0e-5f);

    auto basf = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8("Электроника-004_BASF_LP35.tapedb")));
    EXPECT_TRUE(basf != nullptr);
    if (!basf) return;
    EXPECT_TRUE(basf->getNoise().tapePsdMeasuredL);
    EXPECT_TRUE(basf->getNoise().tapePsdMeasuredR);
    EXPECT_TRUE(basf->getNoise().electronicsPsdMeasuredL);
    EXPECT_TRUE(basf->getNoise().electronicsPsdMeasuredR);
    tapedb::NoiseGenerator noise;
    noise.prepare(48000.0, 512, 2);
    noise.loadFromPackage(*basf);
    const auto& hissL = noise.getHissFirTaps(0);
    const auto& hissR = noise.getHissFirTaps(1);
    float tapDifference = 0.0f;
    for (size_t i = 0; i < hissL.size(); ++i)
        tapDifference = std::max(tapDifference, std::abs(hissL[i] - hissR[i]));
    EXPECT_TRUE(tapDifference > 1.0e-6f);
}

TEST_CASE(NonlinearDsp, CoherentLinearResponseAndConditionalPhysics)
{
    auto package = tapedb::TapeDbPackage::loadFromDirectory(
        getDocumentsDir().getChildFile(juce::String::fromUTF8(kPresetNames[0])));
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::LinearMasterFir fir;
    fir.prepare(48000.0, 512, 2);
    fir.loadFromPackage(*package, false);
    EXPECT_FALSE(package->getLinearResponse().irLinearConsistentL);
    EXPECT_FALSE(fir.isUsingMeasuredIr());
    EXPECT_EQ(fir.getNumTaps(), fir.kActiveTaps);
    EXPECT_EQ(fir.getLatencySamples(), 0);
    constexpr int irBlocks = 8;
    std::vector<float> irLeft(irBlocks * 512), irRight(irBlocks * 512);
    generateSineWave(irLeft, 1000.0, 48000.0, 0.1f);
    irRight = irLeft;
    for (int offset = 0; offset < static_cast<int>(irLeft.size()); offset += 512)
    {
        float* block[2] = {irLeft.data() + offset, irRight.data() + offset};
        fir.process(block, 2, 512);
    }
    const float irRmsL = calculateRms(irLeft.data() + 3072, 1024);
    const float irRmsR = calculateRms(irRight.data() + 3072, 1024);
    EXPECT_NEAR(irRmsL, 0.1f / std::numbers::sqrt2, 0.005f);
    EXPECT_NEAR(irRmsR, 0.1f / std::numbers::sqrt2, 0.005f);
    fir.setFlattestChannelMode(true);
    EXPECT_FALSE(fir.isUsingMeasuredIr());
    EXPECT_EQ(fir.getLatencySamples(), 0);

    tapedb::TapeDispersionFilter dispersion;
    dispersion.prepare(48000.0);
    EXPECT_FALSE(dispersion.configure(tapedb::HeadBumpSpec{}, -1.0f, -1.0f, 48000.0));
    tapedb::TapeSlewRateLimiter slew;
    slew.prepare(48000.0);
    EXPECT_FALSE(slew.configure(22000.0f, 22000.0f, -13.3f, 7.3f, false, 48000.0));
}

TEST_CASE(NonlinearDsp, SimulationProfile_LatencyReductionInMinDelay)
{
    const juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    if (!pkgDir.isDirectory())
    {
        std::cout << "[SKIPPED] Preset directory not found: " << pkgDir.getFullPathName() << std::endl;
        return;
    }

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    tapedb::TapeEngine engine;
    const double fs = 48000.0;
    engine.prepare(tapedb::ProcessConfig{fs, 512, 2});
    engine.loadPreset(*package);

    constexpr int N = 512;
    std::vector<float> l(N, 0.0f), r(N, 0.0f);
    float* ch[2] = { l.data(), r.data() };

    // Precise keeps the measured IR convolution latency plus transport latency.
    const int preciseLatency = engine.getLatencySamples();
    tapedb::AudioParams pFull;
    pFull.fixedLatency = true;
    pFull.wowFlutterEnabled = true;
    pFull.azimuthEnabled = true;
    engine.process(ch, 2, N, pFull);
    EXPECT_EQ(engine.getLatencySamples(), preciseLatency);

    // Minimum Delay uses the minimum-phase mastering path and bypasses W&F/azimuth.
    engine.setFlattestChannelLinear(true);
    tapedb::AudioParams pMinDelay;
    pMinDelay.fixedLatency = false;
    pMinDelay.wowFlutterEnabled = false;
    pMinDelay.azimuthEnabled = false;
    engine.process(ch, 2, N, pMinDelay);
    EXPECT_TRUE(engine.getLatencySamples() < preciseLatency);
    EXPECT_TRUE(engine.getLatencySamples() < 120);
}

TEST_CASE(NonlinearDsp, ThdEstimator_QuietTailAndSilenceDecayWithoutFalseSpikes)
{
    tapedb::ThdEstimator estimator;
    estimator.prepare(48000.0);

    constexpr int blockSize = 256;
    std::vector<float> clean(blockSize), sat(blockSize);

    // Drive saturation with a loud -6 dBFS sine
    for (int b = 0; b < 32; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const double t = static_cast<double>(b * blockSize + i) / 48000.0;
            clean[static_cast<size_t>(i)] = static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 1000.0 * t));
            sat[static_cast<size_t>(i)] = std::tanh(2.5f * clean[static_cast<size_t>(i)]);
        }
        estimator.process(clean.data(), clean.data(), sat.data(), sat.data(), blockSize);
    }
    EXPECT_TRUE(estimator.getThdPercent() > 1.0f);

    // Drop clean input to zero while leaving a decaying -80 dBFS tail in sat
    // (simulating AC-coupled tape remanence / filter ringing after stop).
    float maxSpike = 0.0f;
    for (int b = 0; b < 180; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const int sampleIdx = b * blockSize + i;
            clean[static_cast<size_t>(i)] = 0.0f;
            sat[static_cast<size_t>(i)] = static_cast<float>(1.0e-4 * std::exp(-static_cast<double>(sampleIdx) / 12000.0));
        }
        estimator.process(clean.data(), clean.data(), sat.data(), sat.data(), blockSize);
        maxSpike = std::max(maxSpike, estimator.getThdPercent());
    }

    EXPECT_TRUE(maxSpike < 20.0f);
    EXPECT_NEAR(estimator.getThdPercent(), 0.0f, 0.05f);
}

TEST_CASE(NonlinearDsp, WowFlutterOff_ReturnsDriftToZeroNoCombFilter)
{
    const juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    if (!pkgDir.isDirectory())
    {
        std::cout << "[SKIPPED] Preset directory not found: " << pkgDir.getFullPathName() << std::endl;
        return;
    }

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*package);

    constexpr int blockSize = 512;
    std::vector<float> l(blockSize, 0.0f), r(blockSize, 0.0f);
    float* ch[2] = { l.data(), r.data() };

    tapedb::AudioParams pOn;
    pOn.fixedLatency = true;
    pOn.wowFlutterEnabled = true;
    pOn.wowFlutterDepth = 1.0f;
    pOn.noiseEnabled = false;
    pOn.azimuthEnabled = false;

    // Accumulate capstan speed drift with W&F enabled (1.5 seconds)
    for (int b = 0; b < 140; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
            l[static_cast<size_t>(i)] = r[static_cast<size_t>(i)] = 0.01f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1000.0 * (b * blockSize + i) / 48000.0));
        engine.process(ch, 2, blockSize, pOn);
    }

    // Turn W&F off and allow the 2048-sample return-to-zero cosine splice to finish
    tapedb::AudioParams pOff = pOn;
    pOff.wowFlutterEnabled = false;
    pOff.dryWet = 0.5f;
    for (int b = 0; b < 12; ++b)
    {
        std::fill(l.begin(), l.end(), 0.0f);
        std::fill(r.begin(), r.end(), 0.0f);
        engine.process(ch, 2, blockSize, pOff);
    }

    EXPECT_NEAR(engine.getWowFlutterEngine().getDriftSamples(), 0.0f, 1.0e-3f);

    // Measure impulse alignment at 50% Dry/Wet — must peak crisply at reported latency
    std::vector<float> irL(4096, 0.0f), irR(4096, 0.0f);
    irL[0] = 0.25f;
    irR[0] = 0.25f;
    for (int offset = 0; offset < 4096; offset += blockSize)
    {
        float* ptr[2] = { irL.data() + offset, irR.data() + offset };
        engine.process(ptr, 2, blockSize, pOff);
    }

    int peakIdx = 0;
    float peakVal = 0.0f;
    for (int i = 0; i < 4096; ++i)
    {
        if (std::abs(irL[static_cast<size_t>(i)]) > peakVal)
        {
            peakVal = std::abs(irL[static_cast<size_t>(i)]);
            peakIdx = i;
        }
    }
    EXPECT_EQ(peakIdx, engine.getLatencySamples());
    EXPECT_TRUE(peakVal > 0.20f);
}

TEST_CASE(NonlinearDsp, NoiseAndWowFlutter_NoLeftDropoutAndRecoversFromNan)
{
    const juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    if (!pkgDir.isDirectory())
    {
        std::cout << "[SKIPPED] Preset directory not found: " << pkgDir.getFullPathName() << std::endl;
        return;
    }

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*package);

    constexpr int blockSize = 512;
    std::vector<float> l(blockSize, 0.0f), r(blockSize, 0.0f);
    float* ch[2] = { l.data(), r.data() };

    tapedb::AudioParams p;
    p.fixedLatency = true;
    p.wowFlutterEnabled = true;
    p.wowFlutterDepth = 1.0f;
    p.noiseEnabled = true;
    p.noiseLevel = 1.0f;

    // Inject NaN transient into Left channel only, then continue steady sine
    l[10] = std::numeric_limits<float>::quiet_NaN();
    engine.process(ch, 2, blockSize, p);

    double energyL = 0.0;
    double energyR = 0.0;
    for (int b = 0; b < 40; ++b)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const float s = 0.1f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1000.0 * (b * blockSize + i) / 48000.0));
            l[static_cast<size_t>(i)] = s;
            r[static_cast<size_t>(i)] = s;
        }
        engine.process(ch, 2, blockSize, p);
        for (int i = 0; i < blockSize; ++i)
        {
            EXPECT_TRUE(std::isfinite(l[static_cast<size_t>(i)]));
            EXPECT_TRUE(std::isfinite(r[static_cast<size_t>(i)]));
            if (b >= 30)
            {
                energyL += static_cast<double>(l[static_cast<size_t>(i)]) * l[static_cast<size_t>(i)];
                energyR += static_cast<double>(r[static_cast<size_t>(i)]) * r[static_cast<size_t>(i)];
            }
        }
    }

    const float rmsL = std::sqrt(static_cast<float>(energyL / (10 * blockSize)));
    const float rmsR = std::sqrt(static_cast<float>(energyR / (10 * blockSize)));
    EXPECT_TRUE(rmsL > 0.05f);
    EXPECT_TRUE(rmsR > 0.05f);
}

TEST_CASE(NonlinearDsp, HysteresisEngine_Exact24SampleGroupDelay)
{
    const juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    if (!pkgDir.isDirectory())
    {
        std::cout << "[SKIPPED] Preset directory not found: " << pkgDir.getFullPathName() << std::endl;
        return;
    }

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::HysteresisEngine hyst;
    hyst.prepare(96000.0, 512, 2);
    hyst.configure(*package, 96000.0);

    std::vector<float> buf(256, 0.0f);
    buf[0] = 0.05f;
    hyst.processChannel(0, buf.data(), 256);

    int peakIdx = 0;
    float peakVal = 0.0f;
    for (int i = 0; i < 256; ++i)
    {
        if (std::abs(buf[static_cast<size_t>(i)]) > peakVal)
        {
            peakVal = std::abs(buf[static_cast<size_t>(i)]);
            peakIdx = i;
        }
    }
    EXPECT_EQ(peakIdx, tapedb::HysteresisEngine::kLatencyHostSamples);
}
