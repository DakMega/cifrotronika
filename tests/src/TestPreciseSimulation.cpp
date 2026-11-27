#include "TestHarness.hpp"
#include "PreciseTestFixture.hpp"

#include <tapedb/PhaseResponseFir.hpp>
#include <tapedb/TapeDbPackage.hpp>
#include <tapedb/TapeEngine.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <vector>

namespace
{

using tapedb::test::PrecisePackageOptions;
using tapedb::test::TemporaryPackage;
using tapedb::test::makePrecisePackage;
using tapedb::test::overwriteFloatLe;
using tapedb::test::pureDelayResponse;

std::vector<float> render(tapedb::PhaseResponseFir& fir, const std::vector<float>& input, int blockSize)
{
    std::vector<float> output = input;
    for (size_t offset = 0; offset < output.size(); offset += static_cast<size_t>(blockSize))
    {
        const int count = static_cast<int>(std::min(static_cast<size_t>(blockSize), output.size() - offset));
        float* pointer = output.data() + offset;
        fir.process(&pointer, 1, count);
    }
    return output;
}

size_t peakIndex(const std::vector<float>& samples)
{
    return static_cast<size_t>(std::max_element(samples.begin(), samples.end(),
        [](float a, float b) { return std::abs(a) < std::abs(b); }) - samples.begin());
}

std::complex<double> toneProjection(const std::vector<float>& samples, double sampleRate,
                                    double frequency, size_t start)
{
    std::complex<double> projection(0.0, 0.0);
    const double omega = 2.0 * std::numbers::pi * frequency / sampleRate;
    for (size_t n = start; n < samples.size(); ++n)
        projection += static_cast<double>(samples[n]) * std::exp(std::complex<double>(0.0, -omega * static_cast<double>(n)));
    return projection;
}

double rms(const std::vector<float>& samples, size_t start)
{
    double energy = 0.0;
    for (size_t n = start; n < samples.size(); ++n)
        energy += static_cast<double>(samples[n]) * static_cast<double>(samples[n]);
    return std::sqrt(energy / static_cast<double>(samples.size() - start));
}

tapedb::AudioParams quietParams()
{
    tapedb::AudioParams params;
    params.fixedLatency = false;
    params.noiseEnabled = false;
    params.noiseLevel = 0.0f;
    params.wowFlutterEnabled = false;
    params.wowFlutterDepth = 0.0f;
    params.azimuthEnabled = false;
    params.phaseDispersion = false;
    params.slewRateLimiter = false;
    params.useMeasuredVolterra = false;
    return params;
}

std::pair<std::vector<float>, std::vector<float>> renderEngine(const juce::File& packageDirectory,
                                                                bool bypass, float dryWet,
                                                                float azimuthDelayUs = 0.0f,
                                                                bool azimuthEnabled = false)
{
    auto package = tapedb::TapeDbPackage::loadFromDirectory(packageDirectory);
    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*package);
    engine.setPreciseSimulation(true);
    if (azimuthDelayUs != 0.0f)
        engine.getAzimuthFilter().setAzimuthDelayUs(azimuthDelayUs);
    engine.configureLatency(false, false, azimuthEnabled, bypass);
    const int latency = engine.getLatencySamples();
    std::vector<float> left(static_cast<size_t>(latency + 128), 0.0f);
    std::vector<float> right(static_cast<size_t>(latency + 128), 0.0f);
    left[0] = 1.0f;
    right[0] = 1.0f;
    float* pointers[2] = {left.data(), right.data()};
    auto params = quietParams();
    params.bypass = bypass;
    params.dryWet = dryWet;
    params.azimuthEnabled = azimuthEnabled;
    engine.process(pointers, 2, static_cast<int>(left.size()), params);
    return {left, right};
}

} // namespace

TEST_CASE(PreciseSimulation, SidecarValidationAndMagnitudeOnlyFallback)
{
    PrecisePackageOptions options;
    options.levels = {-6.0f, 6.0f};
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    EXPECT_TRUE(loaded->hasPhaseResponse());
    EXPECT_EQ(loaded->getPhaseResponse().sampleRateHz, 48000);
    EXPECT_EQ(loaded->getPhaseResponse().fftSize, 64);
    EXPECT_EQ(loaded->getPhaseResponse().frequencyBins, 33);
    EXPECT_EQ(loaded->getPhaseResponse().channelData[0].records.size(), static_cast<size_t>(2 * 33));
    EXPECT_EQ(loaded->getPhaseResponse().layout, "level_major_frequency_major_f32");

    auto legacy = makePrecisePackage([](PrecisePackageOptions& value) { value.includePhase = false; });
    auto legacyLoaded = tapedb::TapeDbPackage::loadFromDirectory(legacy.directory);
    EXPECT_FALSE(legacyLoaded->hasPhaseResponse());

    auto wrongSchema = makePrecisePackage(options);
    auto phaseJson = juce::JSON::parse(wrongSchema.directory.getChildFile("phase_response.json"));
    phaseJson.getDynamicObject()->setProperty("schema_version", "2.0");
    tapedb::test::writeJson(wrongSchema.directory.getChildFile("phase_response.json"), phaseJson);
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(wrongSchema.directory), std::runtime_error);

    auto wrongChannels = makePrecisePackage(options);
    phaseJson = juce::JSON::parse(wrongChannels.directory.getChildFile("phase_response.json"));
    auto channels = std::make_unique<juce::Array<juce::var>>();
    channels->add("left");
    channels->add("right");
    phaseJson.getDynamicObject()->setProperty("channels", juce::var(*channels.release()));
    tapedb::test::writeJson(wrongChannels.directory.getChildFile("phase_response.json"), phaseJson);
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(wrongChannels.directory), std::runtime_error);

    auto truncated = makePrecisePackage(options);
    auto sidecar = truncated.directory.getChildFile("phase_response_l.bin");
    juce::MemoryBlock bytes;
    sidecar.loadFileAsData(bytes);
    bytes.setSize(bytes.getSize() - 1);
    sidecar.replaceWithData(bytes.getData(), static_cast<int>(bytes.getSize()));
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(truncated.directory), std::runtime_error);

    for (size_t field : {size_t{0}, size_t{1}, size_t{2}, size_t{3}, size_t{4}})
    {
        auto nonFinite = makePrecisePackage(options);
        overwriteFloatLe(nonFinite.directory.getChildFile("phase_response_l.bin"), field,
                         std::numeric_limits<float>::quiet_NaN());
        EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(nonFinite.directory), std::runtime_error);
    }
}

TEST_CASE(PreciseSimulation, KnownComplexFirImpulseAndPhase)
{
    PrecisePackageOptions options;
    options.levels = {0.0f};
    options.response = [](int, int, int bin) {
        const float omega = 2.0f * std::numbers::pi_v<float> * static_cast<float>(bin) / 64.0f;
        return std::polar(1.0f, -omega * 6.0f);
    };
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(48000.0, 512, 1);
    fir.loadFromPackage(*loaded);
    EXPECT_TRUE(fir.isLoaded());
    const int latency = fir.getLatencySamples();
    EXPECT_EQ(latency, tapedb::PhaseResponseFir::kConvolutionBlockSize + 6);

    std::vector<float> impulse(static_cast<size_t>(latency + 128), 0.0f);
    impulse[0] = 1.0f;
    const auto output = render(fir, impulse, 128);
    EXPECT_EQ(peakIndex(output), static_cast<size_t>(latency));
    EXPECT_NEAR(output[static_cast<size_t>(latency)], 1.0f, 1.0e-5f);
    for (int n = 0; n < latency - 2; ++n)
        EXPECT_NEAR(output[static_cast<size_t>(n)], 0.0f, 1.0e-6f);

    fir.reset();
    constexpr int count = 8192;
    constexpr double frequency = 1000.0;
    std::vector<float> sine(static_cast<size_t>(count));
    for (int n = 0; n < count; ++n)
        sine[static_cast<size_t>(n)] = 0.1f * static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency * n / 48000.0));
    const auto filtered = render(fir, sine, 256);
    std::complex<double> projection(0.0, 0.0);
    for (int n = 4096; n < count; ++n)
        projection += static_cast<double>(filtered[static_cast<size_t>(n)]) *
            std::exp(std::complex<double>(0.0, -2.0 * std::numbers::pi * frequency * n / 48000.0));
    const double expectedPhase = -std::numbers::pi / 2.0 -
        2.0 * std::numbers::pi * frequency * static_cast<double>(latency) / 48000.0;
    double phaseError = std::arg(projection) - expectedPhase;
    while (phaseError > std::numbers::pi) phaseError -= 2.0 * std::numbers::pi;
    while (phaseError < -std::numbers::pi) phaseError += 2.0 * std::numbers::pi;
    EXPECT_NEAR(std::abs(phaseError), 0.0, 1.0e-3);
    EXPECT_NEAR(std::abs(projection), 0.1 * 4096.0 * 0.5, 0.5);
}

TEST_CASE(PreciseSimulation, ComplexAllpassPreservesPreRollAtRuntime)
{
    constexpr int fftSize = 256;
    constexpr int sampleRate = 51200;
    constexpr int alignedLatency = 32;
    constexpr float bulkDelay = -0.1f;
    constexpr float allpassA = 0.8f;
    constexpr int expectedAnchor = alignedLatency + 1;

    PrecisePackageOptions options;
    options.fftSize = fftSize;
    options.sampleRate = sampleRate;
    options.levels = {0.0f};
    options.alignedLeft = alignedLatency;
    options.alignedRight = alignedLatency;
    options.bulkLeft = {bulkDelay};
    options.bulkRight = {bulkDelay};
    options.response = [allpassA](int, int, int bin) {
        const float omega = 2.0f * std::numbers::pi_v<float> * static_cast<float>(bin) /
                            static_cast<float>(fftSize);
        const auto z = std::polar(1.0f, omega);
        return (allpassA + z) / (1.0f + allpassA * z);
    };
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(sampleRate, 512, 1);
    fir.loadFromPackage(*loaded);
    EXPECT_TRUE(fir.isLoaded());
    if (!fir.isLoaded())
        return;

    const int algorithmicLatency = tapedb::PhaseResponseFir::kConvolutionBlockSize;
    const int expectedLatency = algorithmicLatency + expectedAnchor;
    EXPECT_EQ(fir.getChannelLatencySamples(0), expectedLatency);
    EXPECT_EQ(fir.getLatencySamples(), expectedLatency);
    const auto taps = fir.getAlignedTaps(0);
    EXPECT_EQ(peakIndex(taps), static_cast<size_t>(expectedAnchor));
    float preRingEnergy = 0.0f;
    for (int n = 0; n < expectedAnchor; ++n)
        preRingEnergy += taps[static_cast<size_t>(n)] * taps[static_cast<size_t>(n)];
    EXPECT_TRUE(preRingEnergy > 0.1f);

    constexpr double frequency = 1000.0;
    const double omega = 2.0 * std::numbers::pi * frequency / static_cast<double>(sampleRate);
    const auto z = std::polar(1.0, omega);
    const auto expectedResponse = ((static_cast<double>(allpassA) + z) /
                                   (1.0 + static_cast<double>(allpassA) * z)) *
        std::polar(1.0, -omega * static_cast<double>(bulkDelay) -
                           omega * static_cast<double>(expectedAnchor));
    const auto transfer = fir.evaluateTransferFunction(frequency, 0.0f);
    EXPECT_NEAR(std::abs(transfer), 1.0, 1.0e-5);
    EXPECT_NEAR(std::abs(transfer - expectedResponse), 0.0, 1.0e-5);

    std::vector<float> impulse(static_cast<size_t>(algorithmicLatency + taps.size() + 128), 0.0f);
    impulse[0] = 1.0f;
    const auto impulseOutput = render(fir, impulse, 128);
    EXPECT_EQ(peakIndex(impulseOutput), static_cast<size_t>(expectedLatency));
    float convolutionError = 0.0f;
    for (size_t tap = 0; tap < taps.size(); ++tap)
        convolutionError = std::max(convolutionError,
            std::abs(impulseOutput[static_cast<size_t>(algorithmicLatency) + tap] - taps[tap]));
    EXPECT_NEAR(convolutionError, 0.0, 2.0e-5f);

    fir.reset();
    constexpr int count = 8192;
    std::vector<float> sine(static_cast<size_t>(count));
    for (int n = 0; n < count; ++n)
        sine[static_cast<size_t>(n)] = 0.1f * static_cast<float>(
            std::sin(omega * static_cast<double>(n)));
    const auto filtered = render(fir, sine, 256);
    std::complex<double> inputProjection(0.0, 0.0);
    std::complex<double> outputProjection(0.0, 0.0);
    double outputEnergy = 0.0;
    for (int n = 4096; n < count; ++n)
    {
        const auto basis = std::exp(std::complex<double>(0.0, -omega * static_cast<double>(n)));
        inputProjection += static_cast<double>(sine[static_cast<size_t>(n)]) * basis;
        outputProjection += static_cast<double>(filtered[static_cast<size_t>(n)]) * basis;
        outputEnergy += static_cast<double>(filtered[static_cast<size_t>(n)]) *
                        static_cast<double>(filtered[static_cast<size_t>(n)]);
    }
    const auto runtimeTransfer = outputProjection / inputProjection;
    EXPECT_NEAR(std::abs(runtimeTransfer - transfer), 0.0, 2.0e-4);
    EXPECT_NEAR(std::sqrt(outputEnergy / static_cast<double>(count - 4096)),
                0.1 / std::numbers::sqrt2, 2.0e-4);
}

TEST_CASE(PreciseSimulation, LargeFftPreservesFlatMagnitudeAndDelay)
{
    constexpr int fftSize = 16384;
    constexpr int sampleRate = 96000;
    constexpr float delaySamples = 4093.0f;
    PrecisePackageOptions options;
    options.fftSize = fftSize;
    options.sampleRate = sampleRate;
    options.levels = {0.0f};
    options.response = [](int, int, int bin) {
        const double omega = 2.0 * std::numbers::pi * static_cast<double>(bin) /
                             static_cast<double>(fftSize);
        return std::complex<float>(std::polar(1.0, -omega * static_cast<double>(delaySamples)));
    };
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(sampleRate, 512, 1);
    fir.loadFromPackage(*loaded);
    EXPECT_TRUE(fir.isLoaded());
    if (!fir.isLoaded())
        return;

    const int latency = fir.getLatencySamples();
    EXPECT_EQ(latency, tapedb::PhaseResponseFir::kConvolutionBlockSize + static_cast<int>(delaySamples));
    const auto taps = fir.getAlignedTaps(0);
    EXPECT_EQ(peakIndex(taps), static_cast<size_t>(delaySamples));
    EXPECT_NEAR(taps[static_cast<size_t>(delaySamples)], 1.0f, 1.0e-5f);

    for (double frequency : {100.0, 1000.0, 10000.0})
    {
        const auto response = fir.evaluateTransferFunction(frequency, 0.0f);
        const auto expected = std::polar(1.0, -2.0 * std::numbers::pi * frequency *
                                              static_cast<double>(delaySamples) / static_cast<double>(sampleRate));
        EXPECT_NEAR(std::abs(response), 1.0, 1.0e-5);
        EXPECT_NEAR(std::abs(response - expected), 0.0, 1.0e-5);
    }

    std::vector<float> impulse(static_cast<size_t>(latency + 128), 0.0f);
    impulse[0] = 1.0f;
    const auto output = render(fir, impulse, 128);
    EXPECT_EQ(peakIndex(output), static_cast<size_t>(latency));
    EXPECT_NEAR(output[static_cast<size_t>(latency)], 1.0f, 1.0e-5f);
    for (int n = 0; n < latency - 2; ++n)
        EXPECT_NEAR(output[static_cast<size_t>(n)], 0.0f, 1.0e-6f);
}

TEST_CASE(PreciseSimulation, NegativeBulkDelayUsesLinearAlignment)
{
    PrecisePackageOptions options;
    options.levels = {-20.0f, -10.0f, 0.0f, 10.0f, 20.0f};
    options.bulkLeft = {-5.0f, -4.0f, -3.0f, -2.0f, -1.0f};
    options.bulkRight = {-1.0f, -2.0f, -3.0f, -4.0f, -5.0f};
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(48000.0, 512, 2);
    fir.loadFromPackage(*loaded);
    EXPECT_TRUE(fir.isLoaded());
    if (!fir.isLoaded())
        return;
    constexpr int expectedAnchor = 5;
    constexpr int expectedLatency = tapedb::PhaseResponseFir::kConvolutionBlockSize + expectedAnchor;
    EXPECT_EQ(fir.getChannelLatencySamples(0), expectedLatency);
    EXPECT_EQ(fir.getChannelLatencySamples(1), expectedLatency);
    EXPECT_EQ(fir.getLatencySamples(), expectedLatency);
    for (int level = 0; level < static_cast<int>(options.levels.size()); ++level)
    {
        for (int channel = 0; channel < 2; ++channel)
        {
            const auto taps = fir.getAlignedTaps(level, channel);
            EXPECT_EQ(peakIndex(taps), static_cast<size_t>(expectedAnchor));
            EXPECT_NEAR(taps[static_cast<size_t>(expectedAnchor)], 1.0f, 1.0e-5f);
        }
    }

    for (int bulkDelay = -5; bulkDelay <= -1; ++bulkDelay)
    {
        PrecisePackageOptions singleLevel;
        singleLevel.levels = {0.0f};
        singleLevel.bulkLeft = {static_cast<float>(bulkDelay)};
        singleLevel.bulkRight = {static_cast<float>(bulkDelay)};
        auto singlePackage = makePrecisePackage(singleLevel);
        auto singleLoaded = tapedb::TapeDbPackage::loadFromDirectory(singlePackage.directory);
        tapedb::PhaseResponseFir singleFir;
        singleFir.prepare(48000.0, 512, 1);
        singleFir.loadFromPackage(*singleLoaded);
        EXPECT_TRUE(singleFir.isLoaded());
        if (!singleFir.isLoaded())
            continue;
        const int latency = singleFir.getLatencySamples();
        EXPECT_EQ(latency, tapedb::PhaseResponseFir::kConvolutionBlockSize - bulkDelay);
        EXPECT_EQ(singleFir.getChannelLatencySamples(0), latency);

        std::vector<float> impulse(static_cast<size_t>(latency + 128), 0.0f);
        impulse[0] = 1.0f;
        const auto output = render(singleFir, impulse, 128);
        EXPECT_EQ(peakIndex(output), static_cast<size_t>(latency));
        EXPECT_NEAR(output[static_cast<size_t>(latency)], 1.0f, 1.0e-5f);
        for (int n = 0; n < latency - 2; ++n)
            EXPECT_NEAR(output[static_cast<size_t>(n)], 0.0f, 1.0e-6f);

        const auto wet = renderEngine(singlePackage.directory, false, 1.0f);
        const auto dry = renderEngine(singlePackage.directory, false, 0.0f);
        const auto bypass = renderEngine(singlePackage.directory, true, 1.0f);
        EXPECT_EQ(peakIndex(wet.first), static_cast<size_t>(latency));
        EXPECT_EQ(peakIndex(wet.second), static_cast<size_t>(latency));
        EXPECT_EQ(peakIndex(dry.first), static_cast<size_t>(latency));
        EXPECT_EQ(peakIndex(dry.second), static_cast<size_t>(latency));
        EXPECT_EQ(peakIndex(bypass.first), static_cast<size_t>(latency));
        EXPECT_EQ(peakIndex(bypass.second), static_cast<size_t>(latency));
    }
}

TEST_CASE(PreciseSimulation, LongPartitionedFirMatchesDirectConvolution)
{
    PrecisePackageOptions options;
    options.fftSize = 1024;
    options.levels = {0.0f};
    options.response = [](int, int, int bin) {
        return std::complex<float>(1.0f, 0.0f) +
               0.2f * pureDelayResponse(0, 0, bin, 1024, 48000, 300.0f);
    };
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(48000.0, 512, 1);
    fir.loadFromPackage(*loaded);
    const auto taps = fir.getAlignedTaps(0);
    EXPECT_EQ(peakIndex(taps), static_cast<size_t>(0));
    EXPECT_EQ(fir.getLatencySamples(), tapedb::PhaseResponseFir::kConvolutionBlockSize);

    std::vector<float> input(2048);
    for (size_t n = 0; n < input.size(); ++n)
        input[n] = 0.2f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1234.0 * static_cast<double>(n) / 48000.0));
    input[7] += 0.3f;
    const auto output = render(fir, input, 512);
    float maxError = 0.0f;
    for (size_t n = static_cast<size_t>(fir.getLatencySamples()); n < output.size(); ++n)
    {
        float expected = 0.0f;
        const size_t inputIndex = n - static_cast<size_t>(fir.getLatencySamples());
        for (size_t tap = 0; tap <= inputIndex && tap < taps.size(); ++tap)
            expected += taps[tap] * input[inputIndex - tap];
        maxError = std::max(maxError, std::abs(output[n] - expected));
    }
    EXPECT_NEAR(maxError, 0.0f, 1.0e-4f);
}

TEST_CASE(PreciseSimulation, LowConfidenceUsesMinimumPhaseFallback)
{
    PrecisePackageOptions options;
    options.levels = {0.0f};
    options.response = [](int, int, int bin) {
        const float omega = 2.0f * std::numbers::pi_v<float> * static_cast<float>(bin) / 64.0f;
        return std::polar(1.0f, -omega * 6.0f);
    };
    options.confidence = [](int, int, int) { return 0.0f; };
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(48000.0, 512, 1);
    fir.loadFromPackage(*loaded);
    EXPECT_EQ(fir.getLatencySamples(), tapedb::PhaseResponseFir::kConvolutionBlockSize);
    std::vector<float> impulse(static_cast<size_t>(512), 0.0f);
    impulse[0] = 1.0f;
    const auto output = render(fir, impulse, 64);
    EXPECT_EQ(peakIndex(output), static_cast<size_t>(tapedb::PhaseResponseFir::kConvolutionBlockSize));
    EXPECT_NEAR(output[static_cast<size_t>(tapedb::PhaseResponseFir::kConvolutionBlockSize)], 1.0f, 1.0e-5f);
}

TEST_CASE(PreciseSimulation, ZeroConfidenceDeepNullsAreInterpolated)
{
    constexpr int fftSize = 64;
    constexpr int sampleRate = 48000;
    constexpr int firstInvalidBin = 16;
    constexpr int lastInvalidBin = 23;
    PrecisePackageOptions options;
    options.fftSize = fftSize;
    options.sampleRate = sampleRate;
    options.levels = {0.0f};
    options.alignedLeft = 6;
    options.alignedRight = 6;
    options.confidence = [](int, int, int bin) {
        return bin >= firstInvalidBin && bin <= lastInvalidBin ? 0.0f : 1.0f;
    };

    auto package = makePrecisePackage(options);
    auto curvesJson = juce::JSON::parse(package.directory.getChildFile("curves_3d_fan.json"));
    auto* curvesObject = curvesJson.getDynamicObject();
    auto* stepObject = curvesObject->getProperty("steps")[0].getDynamicObject();
    juce::Array<juce::var> frequencies;
    juce::Array<juce::var> magnitudes;
    for (int bin = 0; bin <= fftSize / 2; ++bin)
    {
        frequencies.add(static_cast<float>(bin) * sampleRate / static_cast<float>(fftSize));
        magnitudes.add(bin >= firstInvalidBin && bin <= lastInvalidBin ? -100.0f : 0.0f);
    }
    curvesObject->setProperty("frequencies", frequencies);
    stepObject->setProperty("mag_l_norm", magnitudes);
    stepObject->setProperty("mag_r_norm", magnitudes);
    stepObject->setProperty("mag_s_norm", magnitudes);
    tapedb::test::writeJson(package.directory.getChildFile("curves_3d_fan.json"), curvesJson);

    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(sampleRate, 512, 1);
    fir.loadFromPackage(*loaded);
    EXPECT_TRUE(fir.isLoaded());
    if (!fir.isLoaded())
        return;

    const double binWidth = static_cast<double>(sampleRate) / static_cast<double>(fftSize);
    for (int bin = firstInvalidBin - 2; bin <= lastInvalidBin + 1; ++bin)
    {
        const double frequency = (static_cast<double>(bin) + 0.5) * binWidth;
        EXPECT_TRUE(std::abs(fir.evaluateTransferFunction(frequency, 0.0f)) > 0.9);
    }

    constexpr int expectedAnchor = 6;
    EXPECT_EQ(fir.getLatencySamples(), tapedb::PhaseResponseFir::kConvolutionBlockSize + expectedAnchor);
    const auto taps = fir.getAlignedTaps(0);
    EXPECT_EQ(peakIndex(taps), static_cast<size_t>(expectedAnchor));
    EXPECT_NEAR(taps[static_cast<size_t>(expectedAnchor)], 1.0f, 1.0e-5f);

    std::vector<float> impulse(static_cast<size_t>(fir.getLatencySamples() + 128), 0.0f);
    impulse[0] = 1.0f;
    const auto output = render(fir, impulse, 64);
    EXPECT_EQ(peakIndex(output), static_cast<size_t>(fir.getLatencySamples()));
    EXPECT_NEAR(output[static_cast<size_t>(fir.getLatencySamples())], 1.0f, 1.0e-5f);
    for (int n = 0; n < fir.getLatencySamples() - 2; ++n)
        EXPECT_NEAR(output[static_cast<size_t>(n)], 0.0f, 1.0e-6f);
}

TEST_CASE(PreciseSimulation, BandlimitedDownsamplingPreservesImpulseToneAndPhase)
{
    constexpr int sourceRate = 96000;
    constexpr int sourceDelay = 32;
    PrecisePackageOptions options;
    options.fftSize = 1024;
    options.sampleRate = sourceRate;
    options.levels = {0.0f};
    options.alignedLeft = sourceDelay;
    options.alignedRight = sourceDelay;
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);

    for (double hostRate : {48000.0, 44100.0})
    {
        tapedb::PhaseResponseFir fir;
        fir.prepare(hostRate, 512, 1);
        fir.loadFromPackage(*loaded);
        EXPECT_TRUE(fir.isLoaded());
        if (!fir.isLoaded())
            continue;

        const double expectedDelay = static_cast<double>(sourceDelay) * hostRate / static_cast<double>(sourceRate);
        const double omega = 2.0 * std::numbers::pi * 1000.0 / hostRate;
        const auto expectedResponse = std::polar(1.0, -omega * expectedDelay);
        const auto expectedRuntimeResponse = expectedResponse * std::polar(
            1.0, -omega * static_cast<double>(tapedb::PhaseResponseFir::kConvolutionBlockSize));
        const auto transfer = fir.evaluateTransferFunction(1000.0, 0.0f);
        EXPECT_NEAR(std::abs(transfer), 1.0, 0.01);
        EXPECT_NEAR(std::abs(transfer - expectedResponse), 0.0, 0.005);

        const auto taps = fir.getAlignedTaps(0);
        EXPECT_FALSE(taps.empty());
        if (taps.empty())
            continue;
        const size_t peak = peakIndex(taps);
        EXPECT_EQ(peak, static_cast<size_t>(std::lround(expectedDelay)));
        EXPECT_NEAR(taps[peak], 1.0f, 0.2f);
        if (hostRate == 44100.0)
        {
            float sideEnergy = 0.0f;
            for (size_t n = 0; n < taps.size(); ++n)
            {
                if (n != peak)
                    sideEnergy += taps[n] * taps[n];
            }
            EXPECT_TRUE(sideEnergy > 1.0e-4f); // Fractional-grid sinc interpolation spreads the impulse.
        }

        const int latency = fir.getLatencySamples();
        std::vector<float> impulse(static_cast<size_t>(latency + taps.size() + 64), 0.0f);
        impulse[0] = 1.0f;
        const auto impulseOutput = render(fir, impulse, 128);
        EXPECT_EQ(peakIndex(impulseOutput), static_cast<size_t>(latency));
        float convolutionError = 0.0f;
        for (size_t tap = 0; tap < taps.size(); ++tap)
        {
            convolutionError = std::max(convolutionError,
                std::abs(impulseOutput[static_cast<size_t>(tapedb::PhaseResponseFir::kConvolutionBlockSize) + tap] - taps[tap]));
        }
        EXPECT_NEAR(convolutionError, 0.0f, 2.0e-5f);

        fir.reset();
        constexpr int count = 8192;
        std::vector<float> sine(static_cast<size_t>(count));
        for (int n = 0; n < count; ++n)
            sine[static_cast<size_t>(n)] = 0.1f * static_cast<float>(std::sin(omega * static_cast<double>(n)));
        const auto filtered = render(fir, sine, 256);
        const auto inputProjection = toneProjection(sine, hostRate, 1000.0, 4096);
        const auto outputProjection = toneProjection(filtered, hostRate, 1000.0, 4096);
        const auto runtimeTransfer = outputProjection / inputProjection;
        EXPECT_NEAR(std::abs(runtimeTransfer), 1.0, 0.01);
        EXPECT_NEAR(std::abs(runtimeTransfer - expectedRuntimeResponse), 0.0, 0.005);
        EXPECT_NEAR(rms(filtered, 4096), 0.1 / std::numbers::sqrt2, 5.0e-4);
    }
}

TEST_CASE(PreciseSimulation, BandlimitedDownsamplingRejectsAliasing)
{
    constexpr int sourceRate = 96000;
    PrecisePackageOptions options;
    options.fftSize = 1024;
    options.sampleRate = sourceRate;
    options.levels = {0.0f};
    options.alignedLeft = 32;
    options.alignedRight = 32;
    options.response = [](int, int, int bin) {
        const double frequency = static_cast<double>(bin) * sourceRate / 1024.0;
        // A flat passband with an inverted source-only band makes linear
        // decimation cancel at 1 kHz and at the host alias targets.
        return frequency > static_cast<double>(sourceRate) * 0.25
            ? std::complex<float>(-1.0f, 0.0f)
            : std::complex<float>(1.0f, 0.0f);
    };
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);

    for (double hostRate : {48000.0, 44100.0})
    {
        tapedb::PhaseResponseFir fir;
        fir.prepare(hostRate, 512, 1);
        fir.loadFromPackage(*loaded);
        EXPECT_TRUE(fir.isLoaded());
        if (!fir.isLoaded())
            continue;

        constexpr double sourceOnlyFrequency = 30000.0;
        const double aliasFrequency = std::abs(hostRate - sourceOnlyFrequency);
        EXPECT_TRUE(std::abs(fir.evaluateTransferFunction(1000.0, 0.0f)) > 0.95);
        EXPECT_TRUE(std::abs(fir.evaluateTransferFunction(1000.0, 0.0f)) < 1.05);
        EXPECT_TRUE(std::abs(fir.evaluateTransferFunction(15000.0, 0.0f)) > 0.98);
        EXPECT_TRUE(std::abs(fir.evaluateTransferFunction(aliasFrequency, 0.0f)) > 0.95);

        constexpr int count = 8192;
        std::vector<float> tone(static_cast<size_t>(count));
        for (int n = 0; n < count; ++n)
        {
            tone[static_cast<size_t>(n)] = 0.1f * static_cast<float>(
                std::sin(2.0 * std::numbers::pi * sourceOnlyFrequency * static_cast<double>(n) / hostRate));
        }
        const auto filtered = render(fir, tone, 256);
        const auto aliasedTransfer = toneProjection(filtered, hostRate, aliasFrequency, 4096) /
                                     toneProjection(tone, hostRate, sourceOnlyFrequency, 4096);
        // The source passband at the alias target is unity. Cancellation here
        // would mean that the inverted source-only 30 kHz band leaked through.
        EXPECT_TRUE(std::abs(aliasedTransfer) > 0.95);
    }
}

TEST_CASE(PreciseSimulation, BandlimitedDownsamplingIsBlockSizeInvariant)
{
    constexpr int sourceRate = 96000;
    PrecisePackageOptions options;
    options.fftSize = 1024;
    options.sampleRate = sourceRate;
    options.levels = {0.0f};
    options.alignedLeft = 32;
    options.alignedRight = 32;
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);

    for (double hostRate : {48000.0, 44100.0})
    {
        std::vector<float> input(4096);
        for (size_t n = 0; n < input.size(); ++n)
        {
            input[n] = 0.2f * static_cast<float>(
                std::sin(2.0 * std::numbers::pi * 997.0 * static_cast<double>(n) / hostRate)) +
                0.05f * static_cast<float>(
                    std::sin(2.0 * std::numbers::pi * 3100.0 * static_cast<double>(n) / hostRate));
        }
        input[37] += 0.4f;

        std::vector<float> reference;
        for (int blockSize : {64, 128, 256, 512})
        {
            tapedb::PhaseResponseFir fir;
            fir.prepare(hostRate, blockSize, 1);
            fir.loadFromPackage(*loaded);
            const auto output = render(fir, input, blockSize);
            if (reference.empty())
                reference = output;
            else
            {
                float maxError = 0.0f;
                for (size_t n = 0; n < output.size(); ++n)
                    maxError = std::max(maxError, std::abs(output[n] - reference[n]));
                EXPECT_NEAR(maxError, 0.0f, 1.0e-6f);
            }
        }
    }
}

TEST_CASE(PreciseSimulation, BandlimitedUpsamplingPreservesSourceBandwidth)
{
    constexpr int sourceRate = 48000;
    constexpr int hostRate = 96000;
    constexpr double sourceDelay = 15.5;
    PrecisePackageOptions options;
    options.fftSize = 1024;
    options.sampleRate = sourceRate;
    options.levels = {0.0f};
    options.alignedLeft = 15;
    options.alignedRight = 15;
    options.bulkLeft = {0.5f};
    options.bulkRight = {0.5f};
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(hostRate, 512, 1);
    fir.loadFromPackage(*loaded);
    EXPECT_TRUE(fir.isLoaded());
    if (!fir.isLoaded())
        return;

    const double expectedDelay = sourceDelay * static_cast<double>(hostRate) / static_cast<double>(sourceRate);
    const double omega = 2.0 * std::numbers::pi * 20000.0 / static_cast<double>(hostRate);
    const auto expectedResponse = std::polar(1.0, -omega * expectedDelay);
    const auto expectedRuntimeResponse = expectedResponse * std::polar(
        1.0, -omega * static_cast<double>(tapedb::PhaseResponseFir::kConvolutionBlockSize));
    const auto transfer = fir.evaluateTransferFunction(20000.0, 0.0f);
    EXPECT_NEAR(std::abs(transfer), 1.0, 0.05);
    EXPECT_NEAR(std::abs(transfer - expectedResponse), 0.0, 0.06);

    constexpr int count = 8192;
    std::vector<float> sine(static_cast<size_t>(count));
    for (int n = 0; n < count; ++n)
        sine[static_cast<size_t>(n)] = 0.1f * static_cast<float>(std::sin(omega * static_cast<double>(n)));
    const auto filtered = render(fir, sine, 256);
    const auto runtimeTransfer = toneProjection(filtered, hostRate, 20000.0, 4096) /
                                 toneProjection(sine, hostRate, 20000.0, 4096);
    EXPECT_NEAR(std::abs(runtimeTransfer), 1.0, 0.05);
    EXPECT_NEAR(std::abs(runtimeTransfer - expectedRuntimeResponse), 0.0, 0.06);
}

TEST_CASE(PreciseSimulation, BlockSizeInvariance)
{
    PrecisePackageOptions options;
    options.response = [](int channel, int level, int bin) {
        const float delay = channel == 0 ? 2.0f + static_cast<float>(level) * 2.0f
                                         : 5.0f + static_cast<float>(level) * 3.0f;
        return pureDelayResponse(channel, level, bin, 64, 48000, delay);
    };
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    std::vector<float> input(4096);
    for (size_t n = 0; n < input.size(); ++n)
        input[n] = 0.2f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 997.0 * static_cast<double>(n) / 48000.0)) +
                   0.05f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 3100.0 * static_cast<double>(n) / 48000.0));
    input[37] += 0.4f;

    std::vector<float> reference;
    for (int blockSize : {64, 128, 256, 512})
    {
        tapedb::PhaseResponseFir fir;
        fir.prepare(48000.0, blockSize, 1);
        fir.loadFromPackage(*loaded);
        const auto output = render(fir, input, blockSize);
        if (reference.empty())
            reference = output;
        else
        {
            float maxError = 0.0f;
            for (size_t n = 0; n < output.size(); ++n)
                maxError = std::max(maxError, std::abs(output[n] - reference[n]));
            EXPECT_NEAR(maxError, 0.0f, 1.0e-6f);
        }
    }
}

TEST_CASE(PreciseSimulation, LevelInterpolationIsPhaseAwareAndContinuous)
{
    PrecisePackageOptions options;
    options.levels = {-6.0f, 6.0f};
    options.response = [](int, int level, int bin) {
        if (level == 0)
            return std::complex<float>(1.0f, 0.0f);
        const float omega = 2.0f * std::numbers::pi_v<float> * static_cast<float>(bin) / 64.0f;
        const auto z = std::polar(1.0f, -omega);
        constexpr float a = 0.35f;
        return (a + z) / (1.0f + a * z);
    };
    auto package = makePrecisePackage(options);
    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::PhaseResponseFir fir;
    fir.prepare(48000.0, 512, 1);
    fir.loadFromPackage(*loaded);
    constexpr double frequency = 7000.0;
    const auto lower = fir.evaluateTransferFunction(frequency, -6.0f);
    const auto upper = fir.evaluateTransferFunction(frequency, 6.0f);
    const auto middle = fir.evaluateTransferFunction(frequency, 0.0f);
    const auto expected = 0.5 * (lower + upper);
    EXPECT_NEAR(std::abs(middle - expected), 0.0, 1.0e-5);
    EXPECT_TRUE(std::abs(middle.imag()) > 0.05);
    const auto before = fir.evaluateTransferFunction(frequency, -0.001f);
    const auto after = fir.evaluateTransferFunction(frequency, 0.001f);
    EXPECT_NEAR(std::abs(after - before), 0.0, 0.01);
}

TEST_CASE(PreciseSimulation, FixedLatencyDryWetAndBypassAlignment)
{
    PrecisePackageOptions options;
    options.levels = {0.0f};
    options.response = [](int channel, int, int bin) {
        return pureDelayResponse(channel, 0, bin, 64, 48000, channel == 0 ? 4.0f : 9.0f);
    };
    auto package = makePrecisePackage(options);
    const auto wet = renderEngine(package.directory, false, 1.0f);
    const auto dry = renderEngine(package.directory, false, 0.0f);
    const auto bypass = renderEngine(package.directory, true, 1.0f);
    EXPECT_EQ(peakIndex(wet.first), static_cast<size_t>(260));
    EXPECT_EQ(peakIndex(wet.second), static_cast<size_t>(265));
    EXPECT_EQ(peakIndex(dry.first), static_cast<size_t>(260));
    EXPECT_EQ(peakIndex(dry.second), static_cast<size_t>(265));
    EXPECT_EQ(peakIndex(bypass.first), static_cast<size_t>(260));
    EXPECT_EQ(peakIndex(bypass.second), static_cast<size_t>(265));

    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*loaded);
    engine.setPreciseSimulation(true);
    EXPECT_EQ(engine.getLatencySamples(), 265);
    EXPECT_EQ(engine.getChannelLatencySamples(0), 260);
    EXPECT_EQ(engine.getChannelLatencySamples(1), 265);
    std::vector<float> left(512, 0.0f), right(512, 0.0f);
    float* pointers[2] = {left.data(), right.data()};
    auto params = quietParams();
    params.bypass = true;
    params.wowFlutterEnabled = true;
    engine.process(pointers, 2, 512, params);
    EXPECT_EQ(engine.getLatencySamples(), 265);
}

TEST_CASE(PreciseSimulation, PerChannelAzimuthCompensationTracksProfile)
{
    PrecisePackageOptions options;
    options.levels = {0.0f};
    options.response = [](int channel, int, int bin) {
        return pureDelayResponse(channel, 0, bin, 64, 48000, channel == 0 ? 4.0f : 9.0f);
    };
    auto package = makePrecisePackage(options);
    constexpr float azimuthUs = 2.0f / 48000.0f * 1.0e6f;
    tapedb::AzimuthAllpass azimuth;
    azimuth.prepare(48000.0);
    azimuth.setAzimuthDelayUs(azimuthUs);
    const int leftAzimuth = azimuth.getChannelIntegerDelay(0);
    const int rightAzimuth = azimuth.getChannelIntegerDelay(1);
    const int commonAzimuth = azimuth.getBaseDelaySamples();
    const auto enabledWet = renderEngine(package.directory, false, 1.0f, azimuthUs, true);
    const auto enabledDry = renderEngine(package.directory, false, 0.0f, azimuthUs, true);
    EXPECT_EQ(peakIndex(enabledWet.first), static_cast<size_t>(260 + leftAzimuth));
    EXPECT_EQ(peakIndex(enabledWet.second), static_cast<size_t>(265 + rightAzimuth));
    EXPECT_EQ(peakIndex(enabledDry.first), static_cast<size_t>(260 + leftAzimuth));
    EXPECT_EQ(peakIndex(enabledDry.second), static_cast<size_t>(265 + rightAzimuth));

    const auto disabledWet = renderEngine(package.directory, false, 1.0f, azimuthUs, false);
    const auto disabledDry = renderEngine(package.directory, false, 0.0f, azimuthUs, false);
    EXPECT_EQ(peakIndex(disabledWet.first), static_cast<size_t>(260 + commonAzimuth));
    EXPECT_EQ(peakIndex(disabledWet.second), static_cast<size_t>(265 + commonAzimuth));
    EXPECT_EQ(peakIndex(disabledDry.first), static_cast<size_t>(260 + commonAzimuth));
    EXPECT_EQ(peakIndex(disabledDry.second), static_cast<size_t>(265 + commonAzimuth));
}

TEST_CASE(PreciseSimulation, PreciseOffMatchesLegacyBitForBit)
{
    auto withPhase = makePrecisePackage();
    auto legacyOptions = [](PrecisePackageOptions& value) { value.includePhase = false; };
    auto withoutPhase = makePrecisePackage(legacyOptions);
    auto renderLegacy = [](const juce::File& directory) {
        auto package = tapedb::TapeDbPackage::loadFromDirectory(directory);
        tapedb::TapeEngine engine;
        engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
        engine.loadPreset(*package);
        engine.setPreciseSimulation(false);
        std::vector<float> left(2048), right(2048);
        for (size_t n = 0; n < left.size(); ++n)
        {
            left[n] = 0.2f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1000.0 * static_cast<double>(n) / 48000.0));
            right[n] = 0.15f * static_cast<float>(std::sin(2.0 * std::numbers::pi * 1500.0 * static_cast<double>(n) / 48000.0));
        }
        float* pointers[2] = {left.data(), right.data()};
        auto params = quietParams();
        params.fixedLatency = true;
        for (size_t offset = 0; offset < left.size(); offset += 128)
            engine.process(pointers, 2, 128, params);
        return std::make_pair(left, right);
    };
    const auto phased = renderLegacy(withPhase.directory);
    const auto legacy = renderLegacy(withoutPhase.directory);
    EXPECT_TRUE(phased.first == legacy.first);
    EXPECT_TRUE(phased.second == legacy.second);
}

TEST_CASE(PreciseSimulation, AlternativeNonlinearLatenciesAreNotSummed)
{
    auto package = makePrecisePackage([](PrecisePackageOptions& value) { value.includePhase = false; });
    auto manifest = juce::JSON::parse(package.directory.getChildFile("manifest.json"));
    manifest.getDynamicObject()->setProperty("modules_included", [&] {
        auto modules = std::make_unique<juce::DynamicObject>();
        modules->setProperty("linear_ir", false);
        modules->setProperty("hysteresis", true);
        modules->setProperty("noise_profile", false);
        modules->setProperty("wow_flutter", false);
        modules->setProperty("tape_3d_fan", true);
        return juce::var(modules.release());
    }());
    tapedb::test::writeJson(package.directory.getChildFile("manifest.json"), manifest);
    const std::vector<float> zeros(512 * 512, 0.0f);
    package.directory.getChildFile("lut_hysteresis_pos.bin").replaceWithData(zeros.data(), static_cast<int>(zeros.size() * sizeof(float)));
    package.directory.getChildFile("lut_hysteresis_neg.bin").replaceWithData(zeros.data(), static_cast<int>(zeros.size() * sizeof(float)));
    const std::vector<float> kernel{0.0f, 0.1f, 0.0f};
    package.directory.getChildFile("h2.bin").replaceWithData(kernel.data(), static_cast<int>(kernel.size() * sizeof(float)));
    package.directory.getChildFile("h3.bin").replaceWithData(kernel.data(), static_cast<int>(kernel.size() * sizeof(float)));
    const juce::String volterra = R"({
      "schema":"tapedb.volterra_ir.v1", "source_sample_rate_hz":48000, "max_frequency_hz":1000,
      "input_range_vu":[-24,12],
      "channels":{"left":{"h2":"h2.bin","h3":"h3.bin"},"right":{"h2":"h2.bin","h3":"h3.bin"}}
    })";
    package.directory.getChildFile("volterra_ir.json").replaceWithText(volterra);

    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*loaded);
    const int expected = engine.getLinearMasterFir().getLatencySamples() +
        std::max(engine.getVolterraEngine().getLatencySamples(), tapedb::HysteresisEngine::getLatencySamples());
    EXPECT_EQ(engine.getLatencySamples(), expected);
}

TEST_CASE(PreciseSimulation, MasterModeSwitchCompensatesAzimuthAndMatchesDryDelay)
{
    PrecisePackageOptions options;
    options.levels = {0.0f};
    options.response = [](int channel, int, int bin) {
        return pureDelayResponse(channel, 0, bin, 64, 48000, channel == 0 ? 4.0f : 9.0f);
    };
    constexpr float azimuthUs = 2.0f / 48000.0f * 1.0e6f;
    auto package = makePrecisePackage([&](PrecisePackageOptions& opt) {
        opt.levels = options.levels;
        opt.response = options.response;
    });
    auto manifest = juce::JSON::parse(package.directory.getChildFile("manifest.json"));
    if (auto* obj = manifest.getDynamicObject())
        obj->setProperty("head_azimuth_us", azimuthUs);
    tapedb::test::writeJson(package.directory.getChildFile("manifest.json"), manifest);

    auto loaded = tapedb::TapeDbPackage::loadFromDirectory(package.directory);
    tapedb::TapeEngine engine;
    engine.prepare(tapedb::ProcessConfig{48000.0, 512, 2});
    engine.loadPreset(*loaded);
    engine.setPreciseSimulation(true);
    engine.configureLatency(true, false, false, false, true);

    std::vector<float> wetL(1024, 0.0f), wetR(1024, 0.0f);
    std::vector<float> dryL(1024, 0.0f), dryR(1024, 0.0f);
    wetL[0] = wetR[0] = dryL[0] = dryR[0] = 1.0f;

    auto pMasterWet = quietParams();
    pMasterWet.masterMode = true;
    pMasterWet.azimuthEnabled = true;
    pMasterWet.dryWet = 1.0f;

    float* pWet[2] = { wetL.data(), wetR.data() };
    for (int off = 0; off < 1024; off += 256)
    {
        float* blk[2] = { pWet[0] + off, pWet[1] + off };
        engine.process(blk, 2, 256, pMasterWet);
    }

    engine.reset();
    auto pMasterDry = pMasterWet;
    pMasterDry.dryWet = 0.0f;
    for (int off = 0; off < 1024; off += 256)
    {
        float* blk[2] = { dryL.data() + off, dryR.data() + off };
        engine.process(blk, 2, 256, pMasterDry);
    }

    EXPECT_EQ(peakIndex(wetL), peakIndex(dryL));
    EXPECT_EQ(peakIndex(wetR), peakIndex(dryR));
}
