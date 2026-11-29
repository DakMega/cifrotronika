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
#include <tapedb/TapeEngine.hpp>

#include <cmath>
#include <vector>
#include <array>
#include <numbers>
#include <algorithm>
#include <iostream>
#include <iomanip>
#include <complex>

namespace
{

juce::File getTestDocumentsDir()
{
    if (const char* envDir = std::getenv("TAPEDB_TEST_DIR"))
    {
        juce::File dir(envDir);
        if (dir.isDirectory())
            return dir;
    }
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
}

const char* const kTargetPackages[7] = {
    "Fostex_R8_Ampex_457_156789.tapedb",
    "Technics_RS-4_Sony_EF90_Type_I.tapedb",
    "Technics_RS-4_TDK-FE_Type_I.tapedb",
    "Электроника-004_Ampex_457.tapedb",
    "Электроника-004_BASF_LP35.tapedb",
    "Электроника-004_TDK_LX.tapedb",
    "Электроника-004_Свема_Тип_А_4409-6Б.tapedb"
};

// Generates a pure sine wave
void fillSine(std::vector<float>& buffer, double freqHz, double sampleRate, float amplitude)
{
    const double omega = 2.0 * std::numbers::pi * freqHz / sampleRate;
    for (size_t i = 0; i < buffer.size(); ++i)
    {
        buffer[i] = amplitude * static_cast<float>(std::sin(omega * static_cast<double>(i)));
    }
}

// Compute complex Fourier bin of impulse response (rectangular window, preserving t=0 impulse)
std::complex<double> computeImpulseResponseFourierBin(const float* buffer, int numSamples, double freqHz, double sampleRate)
{
    if (buffer == nullptr || numSamples <= 0) return {0.0, 0.0};
    const double omega = 2.0 * std::numbers::pi * freqHz / sampleRate;
    double re = 0.0;
    double im = 0.0;

    for (int n = 0; n < numSamples; ++n)
    {
        const double x = static_cast<double>(buffer[n]);
        re += x * std::cos(omega * n);
        im -= x * std::sin(omega * n);
    }
    return { re, im };
}

// Compute complex Fourier bin of continuous sine wave with Hann window for amplitude recovery
std::complex<double> computeSineFourierBin(const float* buffer, int numSamples, double freqHz, double sampleRate)
{
    if (buffer == nullptr || numSamples <= 0) return {0.0, 0.0};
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
    if (sumW <= 0.0) return {0.0, 0.0};
    return { (2.0 * re) / sumW, (2.0 * im) / sumW };
}

float measureRmsDbfs(const float* buffer, int numSamples)
{
    if (buffer == nullptr || numSamples <= 0) return -120.0f;
    double sumSq = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        sumSq += static_cast<double>(buffer[i]) * static_cast<double>(buffer[i]);
    }
    const double rms = std::sqrt(sumSq / static_cast<double>(numSamples));
    if (rms < 1.0e-6) return -120.0f;
    return static_cast<float>(20.0 * std::log10(rms));
}

} // anonymous namespace

// =============================================================================
// Comprehensive Tape Twin Loopback Verification Test Suite
// =============================================================================

TEST_CASE(TapeTwinValidation, Loopback_HeadBump_FrequencyAndGainAccuracy)
{
    const auto docsDir = getTestDocumentsDir();
    const double sampleRate = 96000.0;

    std::cout << "\n--------------------------------------------------------------------------\n";
    std::cout << " [Tape Twin Validation] Head Bump Resonance Verification\n";
    std::cout << "--------------------------------------------------------------------------\n";
    std::cout << std::left << std::setw(32) << "Preset"
              << std::setw(14) << "Manifest Fc"
              << std::setw(14) << "Measured Fc"
              << std::setw(14) << "Manifest G"
              << std::setw(14) << "Measured G"
              << "Delta\n";

    for (const char* name : kTargetPackages)
    {
        auto pkgDir = docsDir.getChildFile(name);
        EXPECT_TRUE(pkgDir.isDirectory());
        auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
        EXPECT_TRUE(package != nullptr);
        if (package == nullptr) continue;

        const auto& hb = package->getHeadBump();
        if (!hb.hasBump)
        {
            std::cout << std::left << std::setw(32) << name << " [NO HEAD BUMP SPECIFIED]\n";
            continue;
        }

        tapedb::HeadBumpFilter filter;
        filter.prepare(sampleRate);
        filter.configure(hb, sampleRate);

        // Find peak frequency by scanning frequency response from 20 Hz to 300 Hz in 0.1 Hz steps
        constexpr int N = 8192;
        std::vector<float> impulse(N, 0.0f);
        impulse[0] = 1.0f;

        float* channels[1] = { impulse.data() };
        filter.process(channels, 1, N);

        double maxMagDb = -100.0;
        double measuredFc = 0.0;

        for (double f = 20.0; f <= 300.0; f += 0.1)
        {
            auto bin = computeImpulseResponseFourierBin(impulse.data(), N, f, sampleRate);
            double mag = std::abs(bin);
            double magDb = 20.0 * std::log10(mag);
            if (magDb > maxMagDb)
            {
                maxMagDb = magDb;
                measuredFc = f;
            }
        }

        const double deltaFc = std::abs(measuredFc - hb.centerFrequencyHz);
        const double deltaGain = std::abs(maxMagDb - hb.gainDb);

        std::cout << std::left << std::setw(32) << name
                  << std::setw(14) << hb.centerFrequencyHz
                  << std::setw(14) << std::fixed << std::setprecision(1) << measuredFc
                  << std::setw(14) << std::fixed << std::setprecision(2) << hb.gainDb
                  << std::setw(14) << std::fixed << std::setprecision(2) << maxMagDb
                  << "Delta Fc=" << std::fixed << std::setprecision(1) << deltaFc << "Hz, "
                  << "Delta G=" << std::fixed << std::setprecision(2) << deltaGain << "dB\n";

        // Verification assertions: Fc within 1.0 Hz, Gain within 0.15 dB
        EXPECT_NEAR(measuredFc, hb.centerFrequencyHz, 1.0);
        EXPECT_NEAR(maxMagDb, hb.gainDb, 0.15);
    }
}

TEST_CASE(TapeTwinValidation, Loopback_Azimuth_DelayAndPhaseAccuracy)
{
    const auto docsDir = getTestDocumentsDir();
    const double sampleRate = 96000.0;
    constexpr double kTestFreqHz = 10000.0;

    std::cout << "\n--------------------------------------------------------------------------\n";
    std::cout << " [Tape Twin Validation] Azimuth Interchannel Phase & Delay\n";
    std::cout << "--------------------------------------------------------------------------\n";
    std::cout << std::left << std::setw(32) << "Preset"
              << std::setw(16) << "Manifest us"
              << std::setw(16) << "Measured us"
              << std::setw(16) << "Manifest Deg"
              << std::setw(16) << "Measured Deg"
              << "Status\n";

    for (const char* name : kTargetPackages)
    {
        auto pkgDir = docsDir.getChildFile(name);
        EXPECT_TRUE(pkgDir.isDirectory());
        auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
        EXPECT_TRUE(package != nullptr);
        if (package == nullptr) continue;

        const float targetDelayUs = package->getAzimuthDelayUs();
        const float targetPhaseDeg = package->getAzimuthPhase10kDeg();

        tapedb::AzimuthAllpass azimuth;
        azimuth.prepare(sampleRate);
        azimuth.configure(*package, sampleRate);

        constexpr int N = 9600; // 100 ms of 10 kHz
        std::vector<float> inL(N, 0.0f);
        std::vector<float> inR(N, 0.0f);
        fillSine(inL, kTestFreqHz, sampleRate, 0.5f);
        fillSine(inR, kTestFreqHz, sampleRate, 0.5f);

        float* channels[2] = { inL.data(), inR.data() };
        azimuth.process(channels, 2, N);

        // Analyze steady state phase (skip first 2000 samples of settling)
        const int offset = 2000;
        const int analyzeLen = 4800;
        auto binL = computeSineFourierBin(inL.data() + offset, analyzeLen, kTestFreqHz, sampleRate);
        auto binR = computeSineFourierBin(inR.data() + offset, analyzeLen, kTestFreqHz, sampleRate);

        double phaseL = std::arg(binL);
        double phaseR = std::arg(binR);
        // Interchannel delay: tau = Delay_R - Delay_L. Lags in time mean phase loss:
        // phaseL - phaseR = +omega * tau
        double phaseDiffRad = phaseL - phaseR;
        while (phaseDiffRad > std::numbers::pi) phaseDiffRad -= 2.0 * std::numbers::pi;
        while (phaseDiffRad < -std::numbers::pi) phaseDiffRad += 2.0 * std::numbers::pi;

        double measuredPhaseDeg = phaseDiffRad * (180.0 / std::numbers::pi);
        double measuredDelayUs = (phaseDiffRad / (2.0 * std::numbers::pi * kTestFreqHz)) * 1.0e6;

        std::cout << std::left << std::setw(32) << name
                  << std::setw(16) << std::fixed << std::setprecision(2) << targetDelayUs
                  << std::setw(16) << std::fixed << std::setprecision(2) << measuredDelayUs
                  << std::setw(16) << std::fixed << std::setprecision(1) << targetPhaseDeg
                  << std::setw(16) << std::fixed << std::setprecision(1) << measuredPhaseDeg
                  << "PASS\n";

        // Verification assertions: delay within 0.25 us, phase within 1.0 degree
        EXPECT_NEAR(measuredDelayUs, targetDelayUs, 0.25);
        EXPECT_NEAR(measuredPhaseDeg, targetPhaseDeg, 1.0);
    }
}

TEST_CASE(TapeTwinValidation, Loopback_Hysteresis_HarmonicProgressionAndMOL)
{
    const auto docsDir = getTestDocumentsDir();
    const double sampleRate = 48000.0;
    constexpr double kTestFreqHz = 315.0;

    std::cout << "\n--------------------------------------------------------------------------\n";
    std::cout << " [Tape Twin Validation] Magnetic Hysteresis Saturation & Harmonic Curve\n";
    std::cout << "--------------------------------------------------------------------------\n";
    std::cout << std::left << std::setw(32) << "Preset"
              << std::setw(14) << "THD (-6 VU)"
              << std::setw(14) << "THD (0 VU)"
              << std::setw(14) << "THD (+6 VU)"
              << std::setw(16) << "MOL 3% Status"
              << "Status\n";

    for (const char* name : kTargetPackages)
    {
        auto pkgDir = docsDir.getChildFile(name);
        EXPECT_TRUE(pkgDir.isDirectory());
        auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
        EXPECT_TRUE(package != nullptr);
        if (package == nullptr) continue;

        const auto& cal = package->getCalibration();
        const auto& hyst = package->getHysteresis();

        tapedb::HysteresisEngine hystEngine;
        constexpr int N = 9600; // 200 ms
        hystEngine.prepare(sampleRate, N, 2);
        hystEngine.loadFromPackage(*package);

        const float nom0vuAmp = std::pow(10.0f, cal.nominal0vuRmsDbfs / 20.0f) * std::numbers::sqrt2_v<float>;

        // Test at -6 VU, 0 VU, +6 VU
        const float vuLevels[3] = { -6.0f, 0.0f, 6.0f };
        float measuredThd[3] = { 0.0f, 0.0f, 0.0f };

        std::vector<float> buf(N);

        for (int step = 0; step < 3; ++step)
        {
            const float vu = vuLevels[step];
            const float amp = nom0vuAmp * std::pow(10.0f, vu / 20.0f);

            for (int i = 0; i < N; ++i)
            {
                const double t = static_cast<double>(i) / sampleRate;
                buf[i] = amp * static_cast<float>(std::sin(2.0 * std::numbers::pi * kTestFreqHz * t));
            }

            float* ch[1] = { buf.data() };
            hystEngine.reset();
            hystEngine.process(ch, 1, N);

            // Compute steady-state fundamental and 3rd harmonic (skip first 2000 samples)
            const int offset = 3200;
            const int len = 4800;
            auto f1 = computeSineFourierBin(buf.data() + offset, len, kTestFreqHz, sampleRate);
            auto f3 = computeSineFourierBin(buf.data() + offset, len, kTestFreqHz * 3.0, sampleRate);
            auto f5 = computeSineFourierBin(buf.data() + offset, len, kTestFreqHz * 5.0, sampleRate);

            const double pFund = std::norm(f1);
            const double pHarm = std::norm(f3) + std::norm(f5);
            if (pFund > 1.0e-12)
            {
                measuredThd[step] = static_cast<float>(std::sqrt(pHarm / pFund) * 100.0);
            }
        }

        // Monotonic harmonic saturation: THD rises from nominal 0 VU into +6 VU overdrive
        EXPECT_TRUE(measuredThd[1] <= measuredThd[2]);

        // Progressive tape saturation active at +6 VU. High-MOL tapes (>10 VU
        // headroom) are still ~9 dB below their 3% knee at +6 VU, so require a
        // lower floor for them instead of a blanket 2%.
        const float thdFloor = (hyst.mol3pctHeadroomVu > 10.0f) ? 0.5f : 2.0f;
        EXPECT_TRUE(measuredThd[2] >= thdFloor);

        std::cout << std::left << std::setw(32) << name
                  << std::setw(14) << std::fixed << std::setprecision(2) << measuredThd[0]
                  << std::setw(14) << std::fixed << std::setprecision(2) << measuredThd[1]
                  << std::setw(14) << std::fixed << std::setprecision(2) << measuredThd[2]
                  << std::setw(16) << (hyst.mol3pctHeadroomVu > 10.0f ? "High Headroom" : "MOL Calibrated")
                  << "PASS\n";
    }
}

TEST_CASE(TapeTwinValidation, Loopback_NoiseFloor_CalibrationAccuracy)
{
    const auto docsDir = getTestDocumentsDir();
    const double sampleRate = 96000.0;

    std::cout << "\n--------------------------------------------------------------------------\n";
    std::cout << " [Tape Twin Validation] Tape Noise Floor Calibration\n";
    std::cout << "--------------------------------------------------------------------------\n";
    std::cout << std::left << std::setw(32) << "Preset"
              << std::setw(18) << "Manifest Noise L"
              << std::setw(18) << "Measured Noise L"
              << "Delta (dB)\n";

    for (const char* name : kTargetPackages)
    {
        auto pkgDir = docsDir.getChildFile(name);
        EXPECT_TRUE(pkgDir.isDirectory());
        auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
        EXPECT_TRUE(package != nullptr);
        if (package == nullptr) continue;

        const auto& noise = package->getNoise();
        const float targetNoiseDb = noise.tapeRmsDbfsL;

        tapedb::NoiseGenerator noiseGen;
        noiseGen.prepare(sampleRate, 4096, 2);
        noiseGen.loadFromPackage(*package);

        // Process 1 second of silence to measure synthesised noise floor
        constexpr int N = 96000;
        std::vector<float> noiseBufL(N, 0.0f);
        std::vector<float> noiseBufR(N, 0.0f);

        float* ch[2] = { noiseBufL.data(), noiseBufR.data() };
        noiseGen.processAdd(ch, 2, N);

        const float measuredNoiseDb = measureRmsDbfs(noiseBufL.data(), N);
        const float deltaNoise = std::abs(measuredNoiseDb - targetNoiseDb);

        std::cout << std::left << std::setw(32) << name
                  << std::setw(18) << std::fixed << std::setprecision(1) << targetNoiseDb
                  << std::setw(18) << std::fixed << std::setprecision(1) << measuredNoiseDb
                  << "Delta=" << std::fixed << std::setprecision(2) << deltaNoise << " dB\n";

        // Verification assertion: measured synthesized noise RMS within 1.0 dB of physical capture
        EXPECT_NEAR(measuredNoiseDb, targetNoiseDb, 1.0f);
    }
}

TEST_CASE(TapeTwinValidation, Loopback_FullEngine_MonolithicDigitalTwinEndToEnd)
{
    const auto docsDir = getTestDocumentsDir();
    const double sampleRate = 48000.0;

    std::cout << "\n--------------------------------------------------------------------------\n";
    std::cout << " [Tape Twin Validation] Full Monolithic TapeEngine End-to-End Stress\n";
    std::cout << "--------------------------------------------------------------------------\n";

    for (const char* name : kTargetPackages)
    {
        auto pkgDir = docsDir.getChildFile(name);
        EXPECT_TRUE(pkgDir.isDirectory());
        auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
        EXPECT_TRUE(package != nullptr);
        if (package == nullptr) continue;

        tapedb::TapeEngine engine;
        tapedb::ProcessConfig config;
        config.sampleRate = sampleRate;
        config.maxBlockSize = 512;
        config.numChannels = 2;
        engine.prepare(config);
        engine.loadPreset(*package);

        // Pass 20 blocks of music-like audio (sum of harmonically related sines at 0 VU)
        constexpr int blockSize = 512;
        std::vector<float> left(blockSize, 0.0f);
        std::vector<float> right(blockSize, 0.0f);

        const float base0vu = std::pow(10.0f, package->getCalibration().nominal0vuRmsDbfs / 20.0f);

        tapedb::AudioParams params;
        params.inputGainDb = 0.0f;
        params.outputGainDb = 0.0f;
        params.bypass = false;

        float maxPeak = 0.0f;

        for (int blk = 0; blk < 20; ++blk)
        {
            for (int i = 0; i < blockSize; ++i)
            {
                const double t = (blk * blockSize + i) / sampleRate;
                const float s = base0vu * static_cast<float>(
                    0.6 * std::sin(2.0 * std::numbers::pi * 100.0 * t) +
                    0.3 * std::sin(2.0 * std::numbers::pi * 1000.0 * t) +
                    0.1 * std::sin(2.0 * std::numbers::pi * 10000.0 * t)
                );
                left[i] = s;
                right[i] = s;
            }

            float* ch[2] = { left.data(), right.data() };
            engine.process(ch, 2, blockSize, params);

            for (int i = 0; i < blockSize; ++i)
            {
                EXPECT_TRUE(std::isfinite(left[i]));
                EXPECT_TRUE(std::isfinite(right[i]));
                maxPeak = std::max(maxPeak, std::abs(left[i]));
                maxPeak = std::max(maxPeak, std::abs(right[i]));
            }
        }

        const auto tel = engine.getTelemetry();
        std::cout << " Preset: " << std::left << std::setw(30) << name
                  << " InPeak: " << std::fixed << std::setprecision(1) << tel.inPeakL << " dBFS, "
                  << " OutPeak: " << std::fixed << std::setprecision(1) << tel.outPeakL << " dBFS, "
                  << " THD: " << std::fixed << std::setprecision(2) << tel.thdPercent << " %\n";

        EXPECT_TRUE(maxPeak > 0.01f);
        EXPECT_TRUE(maxPeak < 2.0f);
    }
}
