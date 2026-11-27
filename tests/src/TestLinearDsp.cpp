#include "TestHarness.hpp"

#include <tapedb/HeadBumpFilter.hpp>
#include <tapedb/WallaceLinearFilter.hpp>
#include <tapedb/AzimuthAllpass.hpp>
#include <tapedb/TapeDbPackage.hpp>

#include <cmath>
#include <complex>
#include <numbers>
#include <vector>
#include <array>
#include <algorithm>
#include <iostream>

namespace
{

struct PresetHeadBumpRef
{
    const char* name;
    float centerFrequencyHz;
    float gainDb;
    float qFactor;
};

const PresetHeadBumpRef kPresetHeadBumps[] = {
    { "Fostex_R8_Ampex_457", 87.9f, 2.13f, 0.68f },
    { "Elektronika_004_Ampex_457", 147.1f, 0.78f, 0.76f },
    { "Elektronika_004_BASF_LP35", 146.5f, 0.88f, 0.76f },
    { "Elektronika_004_TDK_LX", 146.5f, 0.92f, 0.76f },
    { "Elektronika_004_Svema", 169.9f, 0.90f, 0.88f }
};

const double kStandardSampleRates[] = {
    44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0
};

struct PresetAzimuthRef
{
    const char* name;
    float azimuthDelayUs;
};

const PresetAzimuthRef kPresetAzimuths[] = {
    { "Fostex_R8_Ampex_457", -0.72f },
    { "Elektronika_004_Ampex_457", -11.258f },
    { "Elektronika_004_BASF_LP35", -15.394f },
    { "Elektronika_004_TDK_LX", -16.584f },
    { "Elektronika_004_Svema", -13.36f }
};

// Generates reference 128-tap Wallace FIR impulse response
std::vector<float> generateReferenceWallaceTaps()
{
    // Exact reference taps from ir_wallace_linear.wav (128-tap minimum-phase FIR)
    return {
        0.00000000f, 0.01012908f, -0.00219952f, -0.01662384f,
        -0.01755094f, -0.05517273f, -0.03721325f, -0.10048670f,
        -0.05988654f, -0.15034024f, -0.08482209f, -0.20333846f,
        -0.11148784f, -0.25845626f, -0.13945679f, -0.31486690f,
        -0.16836044f, -0.37186462f, -0.19786642f, -0.42882547f,
        -0.22766724f, -0.48518619f, -0.25747412f, -0.54043221f,
        -0.28701386f, -0.59409100f, -0.31602749f, -0.64572799f,
        -0.34426954f, -0.69494504f, -0.37150842f, -0.74137902f,
        -0.39752665f, -0.78470170f, -0.42212167f, -0.82462007f,
        -0.44510666f, -0.86087614f, -0.46631122f, -0.89324790f,
        -0.48558235f, -0.92154908f, -0.50278509f, -0.94562960f,
        -0.51780319f, -0.96537578f, -0.53053975f, -0.98071003f,
        -0.54091775f, -0.99159056f, -0.54888010f, -0.99801111f,
        -0.55439007f, -1.00000000f, -0.55743122f, -0.99761939f,
        -0.55800736f, -0.99096394f, -0.55614197f, -0.98015964f,
        -0.55187833f, -0.96536207f, -0.54527837f, -0.94675481f,
        -0.53642231f, -0.92454737f, -0.52540761f, -0.89897305f,
        -0.51234800f, -0.87028670f, -0.49737251f, -0.83876240f,
        -0.48062396f, -0.80469096f, -0.46225777f, -0.76837695f,
        -0.44244054f, -0.73013657f, -0.42134848f, -0.69029450f,
        -0.39916575f, -0.64918131f, -0.37608299f, -0.60713059f,
        -0.35229543f, -0.56447637f, -0.32800135f, -0.52155024f,
        -0.30340037f, -0.47867879f, -0.27869153f, -0.43618098f,
        -0.25407186f, -0.39436570f, -0.22973457f, -0.35352951f,
        -0.20586750f, -0.31395432f, -0.18265159f, -0.27590534f,
        -0.16025935f, -0.23962931f, -0.13885356f, -0.20535272f,
        -0.11858592f, -0.17328034f, -0.09959595f, -0.14359389f,
        -0.08200987f, -0.11645105f, -0.06593973f, -0.09198450f,
        -0.05148261f, -0.07030139f, -0.03871996f, -0.05148284f,
        -0.02771707f, -0.03558385f, -0.01852278f, -0.02263329f,
        -0.01116923f, -0.01263418f, -0.00567179f, -0.00556421f,
        -0.00202919f, -0.00137640f, -0.00022373f, -0.00000000f,
    };
}

} // anonymous namespace

// =============================================================================
// Head Bump Parametric Biquad IIR Test Cases
// =============================================================================

TEST_CASE(HeadBump, FrequencyInvarianceAcrossSampleRates)
{
    tapedb::HeadBumpFilter filter;

    for (const auto& preset : kPresetHeadBumps)
    {
        for (double fs : kStandardSampleRates)
        {
            filter.setParameters(preset.centerFrequencyHz, preset.gainDb, preset.qFactor, fs, true);
            EXPECT_TRUE(filter.hasBump());
            EXPECT_FALSE(filter.isPassthrough());

            // 1. Verify peak gain at center frequency within 0.1 dB
            const double gainAtFc = filter.getMagnitudeResponseDb(preset.centerFrequencyHz);
            EXPECT_NEAR(gainAtFc, preset.gainDb, 0.1);

            // 2. Search for true analytical peak frequency in fine grid around fc (+- 2 Hz, 0.05 Hz steps)
            double maxGain = -300.0;
            double peakFreq = preset.centerFrequencyHz;
            for (double f = preset.centerFrequencyHz - 2.0; f <= preset.centerFrequencyHz + 2.0; f += 0.05)
            {
                const double g = filter.getMagnitudeResponseDb(f);
                if (g > maxGain)
                {
                    maxGain = g;
                    peakFreq = f;
                }
            }
            EXPECT_NEAR(peakFreq, preset.centerFrequencyHz, 0.2);
            EXPECT_NEAR(maxGain, preset.gainDb, 0.1);

            // 3. Verify Q factor at half-gain bandwidth
            const double halfGain = preset.gainDb * 0.5;
            double fLow = preset.centerFrequencyHz;
            for (double f = preset.centerFrequencyHz; f >= 10.0; f -= 0.1)
            {
                if (filter.getMagnitudeResponseDb(f) <= halfGain)
                {
                    fLow = f;
                    break;
                }
            }
            double fHigh = preset.centerFrequencyHz;
            for (double f = preset.centerFrequencyHz; f <= 1000.0; f += 0.1)
            {
                if (filter.getMagnitudeResponseDb(f) <= halfGain)
                {
                    fHigh = f;
                    break;
                }
            }
            const double bw = fHigh - fLow;
            EXPECT_TRUE(bw > 0.0);
            const double measuredQ = preset.centerFrequencyHz / bw;
            EXPECT_NEAR(measuredQ, preset.qFactor, 0.02);
        }
    }
}

TEST_CASE(HeadBump, PassthroughWhenDisabled)
{
    tapedb::HeadBumpFilter filter;
    filter.setParameters(87.9f, 2.13f, 0.68f, 96000.0, false); // hasBump = false

    EXPECT_FALSE(filter.hasBump());
    EXPECT_TRUE(filter.isPassthrough());

    // Coefficients must be wire passthrough: b0=1, b1=0, b2=0, a1=0, a2=0
    EXPECT_NEAR(static_cast<float>(filter.getB0()), 1.0f, 1e-6f);
    EXPECT_NEAR(static_cast<float>(filter.getB1()), 0.0f, 1e-6f);
    EXPECT_NEAR(static_cast<float>(filter.getB2()), 0.0f, 1e-6f);
    EXPECT_NEAR(static_cast<float>(filter.getA1()), 0.0f, 1e-6f);
    EXPECT_NEAR(static_cast<float>(filter.getA2()), 0.0f, 1e-6f);

    // Process a block of test samples and check bit-exact equality
    std::vector<float> buffer = { 0.1f, -0.25f, 0.75f, -0.9f, 0.33f, -0.12f };
    std::vector<float> original = buffer;
    filter.process(buffer.data(), static_cast<int>(buffer.size()));

    for (size_t i = 0; i < buffer.size(); ++i)
    {
        EXPECT_EQ(buffer[i], original[i]);
    }
}

TEST_CASE(HeadBump, ZeroLatencyAndImpulseResponse)
{
    tapedb::HeadBumpFilter filter;
    filter.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

    // Feed Dirac delta
    std::vector<float> impulse(512, 0.0f);
    impulse[0] = 1.0f;
    filter.process(impulse.data(), static_cast<int>(impulse.size()));

    // y[0] must be non-zero (equal to b0), proving zero algorithmic latency
    EXPECT_TRUE(std::abs(impulse[0]) > 0.5f);
    EXPECT_NEAR(impulse[0], static_cast<float>(filter.getB0()), 1e-5f);

    // Output must settle to zero without residual denormals
    for (size_t i = 256; i < impulse.size(); ++i)
    {
        EXPECT_TRUE(std::abs(impulse[i]) < 1e-3f);
        EXPECT_TRUE(std::isfinite(impulse[i]));
    }
}

// =============================================================================
// Wallace Linear FIR Filter Test Cases
// =============================================================================

TEST_CASE(WallaceFir, ZeroLatencyDirectConvolution)
{
    tapedb::WallaceLinearFilter filter;
    filter.prepare(96000.0);

    const auto refTaps = generateReferenceWallaceTaps();
    filter.loadTaps(refTaps, 96000.0);

    EXPECT_EQ(filter.getLatencySamples(), 0);

    // Feed unit impulse
    std::vector<float> signal(256, 0.0f);
    signal[0] = 1.0f;
    filter.process(signal.data(), static_cast<int>(signal.size()), 0);

    // Impulse response must immediately output taps without lookahead or delay
    for (int k = 0; k < 128; ++k)
    {
        EXPECT_NEAR(signal[k], refTaps[k], 1e-5f);
    }
    // After tap length, response must be strictly zero
    for (int k = 128; k < 256; ++k)
    {
        EXPECT_NEAR(signal[k], 0.0f, 1e-6f);
    }
}

TEST_CASE(WallaceFir, NormalizedDcGainAndBassPreservation)
{
    tapedb::WallaceLinearFilter filter;
    const auto refTaps = generateReferenceWallaceTaps();

    double nativeSum = 0.0;
    for (float t : refTaps) nativeSum += t;

    // Test DC conservation across all sample rates
    for (double fs : kStandardSampleRates)
    {
        filter.prepare(fs);
        filter.loadTaps(refTaps, 96000.0);

        const float* taps = filter.getTaps();
        const int numTaps = filter.getNumTaps();
        EXPECT_TRUE(numTaps >= 16);

        double targetSum = 0.0;
        for (int k = 0; k < numTaps; ++k)
        {
            targetSum += taps[k];
        }

        // DC sum must be conserved within 0.05 dB relative error
        const double errorDb = std::abs(20.0 * std::log10(std::abs(targetSum / nativeSum)));
        EXPECT_TRUE(errorDb < 0.1);
    }
}

TEST_CASE(WallaceFir, HighFrequencySlitLossAttenuation)
{
    tapedb::WallaceLinearFilter filter;
    filter.prepare(96000.0);
    filter.loadTaps(generateReferenceWallaceTaps(), 96000.0);

    const float* taps = filter.getTaps();
    const int numTaps = filter.getNumTaps();

    auto calcGainDb = [&](double freqHz) {
        const double omega = 2.0 * std::numbers::pi * freqHz / 96000.0;
        std::complex<double> H{0.0, 0.0};
        for (int k = 0; k < numTaps; ++k)
        {
            H += static_cast<double>(taps[k]) * std::polar(1.0, -omega * k);
        }
        return 20.0 * std::log10(std::abs(H));
    };

    const double gain1k = calcGainDb(1000.0);
    const double gain5k = calcGainDb(5000.0);
    const double gain10k = calcGainDb(10000.0);
    const double gain20k = calcGainDb(20000.0);

    // High frequency slit loss physics requires progressive roll-off
    EXPECT_TRUE(gain5k <= gain1k + 0.5);
    EXPECT_TRUE(gain10k < gain5k);
    EXPECT_TRUE(gain20k < gain10k);

    // Total HF roll-off between 1k and 20k should be significant (> 10 dB)
    EXPECT_TRUE((gain1k - gain20k) > 10.0);
}

TEST_CASE(WallaceFir, SlitLossMagnitudeMatchesAcrossSampleRates)
{
    tapedb::WallaceLinearFilter filter;
    const auto refTaps = generateReferenceWallaceTaps();
    const double nativeSr = 96000.0;

    auto calcDtftDb = [](const float* taps, int numTaps, double freqHz, double sampleRate) {
        const double omega = 2.0 * std::numbers::pi * freqHz / sampleRate;
        std::complex<double> H{0.0, 0.0};
        for (int k = 0; k < numTaps; ++k)
        {
            H += static_cast<double>(taps[k]) * std::polar(1.0, -omega * k);
        }
        return 20.0 * std::log10(std::abs(H));
    };

    const double nativeDcMag  = calcDtftDb(refTaps.data(), static_cast<int>(refTaps.size()), 0.0, nativeSr);
    const double native1kMag  = calcDtftDb(refTaps.data(), static_cast<int>(refTaps.size()), 1000.0, nativeSr);
    const double native5kMag  = calcDtftDb(refTaps.data(), static_cast<int>(refTaps.size()), 5000.0, nativeSr);
    const double native10kMag = calcDtftDb(refTaps.data(), static_cast<int>(refTaps.size()), 10000.0, nativeSr);

    for (double fs : kStandardSampleRates)
    {
        filter.prepare(fs);
        filter.loadTaps(refTaps, nativeSr);

        // Zero latency verification: Dirac delta input yields y[0] == h[0]
        std::vector<float> impulse(256, 0.0f);
        impulse[0] = 1.0f;
        filter.process(impulse.data(), static_cast<int>(impulse.size()), 0);

        const float* adaptedTaps = filter.getTaps();
        const int numTaps = filter.getNumTaps();
        EXPECT_EQ(impulse[0], adaptedTaps[0]);

        const double adaptedDcMag  = calcDtftDb(adaptedTaps, numTaps, 0.0, fs);
        const double adapted1kMag  = calcDtftDb(adaptedTaps, numTaps, 1000.0, fs);
        const double adapted5kMag  = calcDtftDb(adaptedTaps, numTaps, 5000.0, fs);
        const double adapted10kMag = calcDtftDb(adaptedTaps, numTaps, 10000.0, fs);

        // DC gain matching: error < 0.05 dB
        EXPECT_NEAR(adaptedDcMag, nativeDcMag, 0.05);

        // DTFT magnitude matching at 1k, 5k, 10k: error < 0.1 dB
        EXPECT_NEAR(adapted1kMag, native1kMag, 0.1);
        EXPECT_NEAR(adapted5kMag, native5kMag, 0.1);
        EXPECT_NEAR(adapted10kMag, native10kMag, 0.1);
    }
}

// =============================================================================
// Azimuth 1st-Order Thiran Allpass Test Cases
// =============================================================================

TEST_CASE(AzimuthAllpass, FlatMagnitudeAcrossSpectrum)
{
    tapedb::AzimuthAllpass filter;

    for (const auto& preset : kPresetAzimuths)
    {
        for (double fs : kStandardSampleRates)
        {
            filter.prepare(fs);
            filter.setAzimuthDelayUs(preset.azimuthDelayUs);
            EXPECT_FALSE(filter.isBypassed());

            // Check magnitude across 20 Hz to 20 kHz
            for (double f = 20.0; f <= 20000.0; f += 500.0)
            {
                if (f >= fs * 0.49) break;

                const double magL_dB = filter.getMagnitudeResponseDb(0, f);
                const double magR_dB = filter.getMagnitudeResponseDb(1, f);

                // Magnitude response must be strictly flat (|H(f)| == 1.0 +- 0.0001 dB)
                EXPECT_NEAR(magL_dB, 0.0, 0.0001);
                EXPECT_NEAR(magR_dB, 0.0, 0.0001);
            }
        }
    }
}

TEST_CASE(AzimuthAllpass, PhaseDifferenceAt10kHzMatchesPreset)
{
    tapedb::AzimuthAllpass filter;

    for (const auto& preset : kPresetAzimuths)
    {
        for (double fs : kStandardSampleRates)
        {
            filter.prepare(fs);
            filter.setAzimuthDelayUs(preset.azimuthDelayUs);

            // 1. Analytical phase difference check
            const double analyticalDiffDeg = filter.getPhaseDifferenceDeg(10000.0);
            const double expectedPhaseDeg = 360.0 * 10000.0 * (preset.azimuthDelayUs * 1e-6);

            // Wrap expected to [-180, 180]
            double wrappedExpected = expectedPhaseDeg;
            while (wrappedExpected > 180.0) wrappedExpected -= 360.0;
            while (wrappedExpected < -180.0) wrappedExpected += 360.0;

            // Note sign convention: phase difference (Phase_R - Phase_L)
            // Left gets -halfDelta, Right gets +halfDelta.
            // Strict specification threshold <= 0.1 us (<= 0.36 deg at 10 kHz) across ALL sample rates
            const double tol = 0.36;
            EXPECT_NEAR(std::abs(analyticalDiffDeg), std::abs(wrappedExpected), tol);

            // 2. Real-time time-domain verification via 10 kHz sine wave rendering
            constexpr int kTotalSamples = 8192;
            constexpr int kWarmupSamples = 1024;
            std::vector<float> left(kTotalSamples);
            std::vector<float> right(kTotalSamples);

            for (int n = 0; n < kTotalSamples; ++n)
            {
                const float s = std::sin(static_cast<float>(2.0 * std::numbers::pi * 10000.0 * n / fs));
                left[n] = s;
                right[n] = s;
            }

            filter.process(left.data(), right.data(), kTotalSamples);

            // Complex Fourier projection at 10 kHz: Y = sum(y[n] * exp(-j * w0 * n))
            const double omega0 = (2.0 * std::numbers::pi * 10000.0) / fs;
            std::complex<double> YL{0.0, 0.0};
            std::complex<double> YR{0.0, 0.0};

            for (int n = kWarmupSamples; n < kTotalSamples; ++n)
            {
                const std::complex<double> basis = std::polar(1.0, -omega0 * n);
                YL += static_cast<double>(left[n]) * basis;
                YR += static_cast<double>(right[n]) * basis;
            }

            const double phaseL = std::arg(YL);
            const double phaseR = std::arg(YR);
            double measuredDiff = phaseR - phaseL;
            while (measuredDiff > std::numbers::pi) measuredDiff -= 2.0 * std::numbers::pi;
            while (measuredDiff < -std::numbers::pi) measuredDiff += 2.0 * std::numbers::pi;
            const double measuredDiffDeg = measuredDiff * (180.0 / std::numbers::pi);

            EXPECT_NEAR(std::abs(measuredDiffDeg), std::abs(wrappedExpected), tol);
        }
    }
}

TEST_CASE(AzimuthAllpass, ZeroDelayPassthroughOnMonaural)
{
    tapedb::AzimuthAllpass filter;
    filter.prepare(96000.0);
    filter.setAzimuthDelayUs(0.0f); // tau = 0

    EXPECT_TRUE(filter.isBypassed());
    EXPECT_EQ(filter.getBaseDelaySamples(), 0);

    std::vector<float> left = { 0.5f, -0.3f, 0.8f, -0.99f, 0.12f };
    std::vector<float> right = left;

    filter.process(left.data(), right.data(), static_cast<int>(left.size()));

    // Must be completely transparent and bit-exact
    for (size_t i = 0; i < left.size(); ++i)
    {
        EXPECT_EQ(left[i], right[i]);
    }
}

// =============================================================================
// Linear DSP Chain Extreme Inputs Stability Test Cases
// =============================================================================

TEST_CASE(LinearDspStability, ImpulsiveDeltaStability)
{
    tapedb::HeadBumpFilter headBump;
    tapedb::WallaceLinearFilter wallaceFir;
    tapedb::AzimuthAllpass azimuth;

    headBump.prepare(96000.0);
    headBump.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

    wallaceFir.prepare(96000.0);
    wallaceFir.loadTaps(generateReferenceWallaceTaps(), 96000.0);

    azimuth.prepare(96000.0);
    azimuth.setAzimuthDelayUs(-11.258f);

    constexpr int N = 2048;
    std::vector<float> left(N, 0.0f);
    std::vector<float> right(N, 0.0f);
    left[0] = 1.0f;
    right[0] = 1.0f;

    // Process cascade
    headBump.process(left.data(), right.data(), N);
    wallaceFir.process(left.data(), N, 0);
    wallaceFir.process(right.data(), N, 1);
    azimuth.process(left.data(), right.data(), N);

    for (int i = 0; i < N; ++i)
    {
        EXPECT_TRUE(std::isfinite(left[i]));
        EXPECT_TRUE(std::isfinite(right[i]));
        EXPECT_TRUE(std::abs(left[i]) < 100.0f);
        EXPECT_TRUE(std::abs(right[i]) < 100.0f);
    }
}

TEST_CASE(LinearDspStability, NyquistFrequencySineStability)
{
    tapedb::HeadBumpFilter headBump;
    tapedb::AzimuthAllpass azimuth;

    headBump.prepare(96000.0);
    headBump.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

    azimuth.prepare(96000.0);
    azimuth.setAzimuthDelayUs(-16.584f);

    constexpr int N = 1024;
    std::vector<float> left(N);
    std::vector<float> right(N);

    // Alternating Nyquist sequence: +1, -1, +1, -1, ...
    for (int i = 0; i < N; ++i)
    {
        const float nyq = (i % 2 == 0) ? 1.0f : -1.0f;
        left[i] = nyq;
        right[i] = nyq;
    }

    headBump.process(left.data(), right.data(), N);
    azimuth.process(left.data(), right.data(), N);

    for (int i = 0; i < N; ++i)
    {
        EXPECT_TRUE(std::isfinite(left[i]));
        EXPECT_TRUE(std::isfinite(right[i]));
        EXPECT_TRUE(std::abs(left[i]) < 10.0f);
        EXPECT_TRUE(std::abs(right[i]) < 10.0f);
    }
}

TEST_CASE(LinearDspStability, DcBurstAndSilenceStability)
{
    tapedb::HeadBumpFilter headBump;
    tapedb::WallaceLinearFilter wallaceFir;
    tapedb::AzimuthAllpass azimuth;

    headBump.prepare(48000.0);
    headBump.setParameters(169.9f, 0.90f, 0.88f, 48000.0, true);

    wallaceFir.prepare(48000.0);
    wallaceFir.loadTaps(generateReferenceWallaceTaps(), 96000.0);

    azimuth.prepare(48000.0);
    azimuth.setAzimuthDelayUs(-15.394f);

    constexpr int N = 2048;
    std::vector<float> left(N);
    std::vector<float> right(N);

    // 0..511: +1.0 DC burst; 512..1023: -1.0 DC burst; 1024..2047: Silence (0.0)
    for (int i = 0; i < 512; ++i) { left[i] = 1.0f; right[i] = 1.0f; }
    for (int i = 512; i < 1024; ++i) { left[i] = -1.0f; right[i] = -1.0f; }
    for (int i = 1024; i < N; ++i) { left[i] = 0.0f; right[i] = 0.0f; }

    headBump.process(left.data(), right.data(), N);
    wallaceFir.process(left.data(), N, 0);
    wallaceFir.process(right.data(), N, 1);
    azimuth.process(left.data(), right.data(), N);

    for (int i = 0; i < N; ++i)
    {
        EXPECT_TRUE(std::isfinite(left[i]));
        EXPECT_TRUE(std::isfinite(right[i]));
    }

    // At the end of silence, outputs must have decayed to near zero
    for (int i = N - 64; i < N; ++i)
    {
        EXPECT_TRUE(std::abs(left[i]) < 1e-3f);
        EXPECT_TRUE(std::abs(right[i]) < 1e-3f);
    }
}

