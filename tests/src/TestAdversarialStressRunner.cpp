#include "TestHarness.hpp"
#include <tapedb/HeadBumpFilter.hpp>
#include <tapedb/WallaceLinearFilter.hpp>
#include <tapedb/AzimuthAllpass.hpp>
#include <tapedb/TapeDbPackage.hpp>

#include <juce_core/juce_core.h>

#include <cmath>
#include <numbers>
#include <random>
#include <thread>
#include <vector>
#include <array>
#include <atomic>
#include <limits>
#include <fstream>
#include <filesystem>
#if defined(__APPLE__)
#include <mach/mach.h>
#endif

// ==============================================================================
// Global Memory Allocation Hook for Zero-Allocation Audio Verification
// ==============================================================================
inline thread_local bool t_inAudioProcessing = false;
inline std::atomic<uint64_t> g_audioAllocationsCount{0};

void* operator new(std::size_t size)
{
    if (t_inAudioProcessing)
    {
        g_audioAllocationsCount.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete(void* p) noexcept
{
    std::free(p);
}

void operator delete(void* p, std::size_t) noexcept
{
    std::free(p);
}

void* operator new[](std::size_t size)
{
    if (t_inAudioProcessing)
    {
        g_audioAllocationsCount.fetch_add(1, std::memory_order_relaxed);
    }
    void* p = std::malloc(size);
    if (!p) throw std::bad_alloc();
    return p;
}

void operator delete[](void* p) noexcept
{
    std::free(p);
}

void operator delete[](void* p, std::size_t) noexcept
{
    std::free(p);
}

namespace
{

size_t getProcessRssBytes()
{
#if defined(__APPLE__)
    mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
    {
        return static_cast<size_t>(info.resident_size);
    }
#endif
    return 0;
}

std::vector<float> generateSine(double freq, double sampleRate, int numSamples, float amp = 0.5f)
{
    std::vector<float> buf(numSamples);
    const double phaseInc = (2.0 * std::numbers::pi * freq) / sampleRate;
    double phase = 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        buf[i] = static_cast<float>(amp * std::sin(phase));
        phase += phaseInc;
        if (phase >= 2.0 * std::numbers::pi)
            phase -= 2.0 * std::numbers::pi;
    }
    return buf;
}

std::vector<float> generateMultiTone(double sampleRate, int numSamples)
{
    std::vector<float> buf(numSamples, 0.0f);
    const double freqs[] = { 60.0, 250.0, 1000.0, 4000.0, 12000.0 };
    for (double f : freqs)
    {
        const double phaseInc = (2.0 * std::numbers::pi * f) / sampleRate;
        double phase = 0.0;
        for (int i = 0; i < numSamples; ++i)
        {
            buf[i] += static_cast<float>(0.15 * std::sin(phase));
            phase += phaseInc;
            if (phase >= 2.0 * std::numbers::pi)
                phase -= 2.0 * std::numbers::pi;
        }
    }
    return buf;
}

} // namespace

// ==============================================================================
// 1. Non-finite & Corrupted Inputs Fuzzing
// ==============================================================================

TEST_CASE(AdversarialFuzzing, HeadBump_NaN_BlockAndRecovery)
{
    tapedb::HeadBumpFilter filter;
    filter.prepare(96000.0);
    filter.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

    constexpr int kBlockSize = 512;
    std::vector<float> poisoned(kBlockSize, std::numeric_limits<float>::quiet_NaN());

    // 1. Process block of NaNs
    EXPECT_NO_THROW(filter.process(poisoned.data(), kBlockSize));

    // 2. Verify state was flushed / sanitized at end of block
    auto state = filter.getState(0);
    EXPECT_TRUE(std::isfinite(state.s1));
    EXPECT_TRUE(std::isfinite(state.s2));
    EXPECT_EQ(state.s1, 0.0f);
    EXPECT_EQ(state.s2, 0.0f);

    // 3. Process clean sine wave
    auto clean = generateSine(100.0, 96000.0, kBlockSize, 0.5f);
    EXPECT_NO_THROW(filter.process(clean.data(), kBlockSize));

    // 4. Verify clean block is 100% finite and has non-zero amplitude
    float maxAbs = 0.0f;
    for (float val : clean)
    {
        EXPECT_TRUE(std::isfinite(val));
        maxAbs = std::max(maxAbs, std::abs(val));
    }
    EXPECT_TRUE(maxAbs > 0.1f);
}

TEST_CASE(AdversarialFuzzing, HeadBump_Inf_BlockAndRecovery)
{
    tapedb::HeadBumpFilter filter;
    filter.prepare(96000.0);
    filter.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

    constexpr int kBlockSize = 512;
    std::vector<float> posInf(kBlockSize, std::numeric_limits<float>::infinity());
    std::vector<float> negInf(kBlockSize, -std::numeric_limits<float>::infinity());

    EXPECT_NO_THROW(filter.process(posInf.data(), kBlockSize));
    auto stPos = filter.getState(0);
    EXPECT_EQ(stPos.s1, 0.0f);
    EXPECT_EQ(stPos.s2, 0.0f);

    EXPECT_NO_THROW(filter.process(negInf.data(), kBlockSize));
    auto stNeg = filter.getState(0);
    EXPECT_EQ(stNeg.s1, 0.0f);
    EXPECT_EQ(stNeg.s2, 0.0f);

    // Resume valid audio
    auto clean = generateSine(200.0, 96000.0, kBlockSize, 0.4f);
    filter.process(clean.data(), kBlockSize);
    for (float val : clean)
    {
        EXPECT_TRUE(std::isfinite(val));
    }
}

TEST_CASE(AdversarialFuzzing, HeadBump_Denormal_And_HugeFloat)
{
    tapedb::HeadBumpFilter filter;
    filter.prepare(96000.0);
    filter.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

    constexpr int kBlockSize = 256;
    // Denormal floats (1e-35f)
    std::vector<float> denormals(kBlockSize, 1.0e-35f);
    EXPECT_NO_THROW(filter.process(denormals.data(), kBlockSize));
    auto stDenorm = filter.getState(0);
    EXPECT_TRUE(std::isfinite(stDenorm.s1));
    EXPECT_TRUE(std::isfinite(stDenorm.s2));

    // Huge float input (1e30f)
    std::vector<float> hugeFloats(kBlockSize, 1.0e30f);
    EXPECT_NO_THROW(filter.process(hugeFloats.data(), kBlockSize));
    auto stHuge = filter.getState(0);
    EXPECT_TRUE(std::isfinite(stHuge.s1));
    EXPECT_TRUE(std::isfinite(stHuge.s2));

    // Verify recovery after huge float when 50,000 samples of clean audio pass
    constexpr int kRecoverySamples = 50000;
    auto cleanAudio = generateSine(80.0, 96000.0, kRecoverySamples, 0.1f);
    filter.process(cleanAudio.data(), kRecoverySamples);
    
    // Last 1000 samples must be completely bounded to normal audio range
    for (int i = kRecoverySamples - 1000; i < kRecoverySamples; ++i)
    {
        EXPECT_TRUE(std::isfinite(cleanAudio[i]));
        EXPECT_TRUE(std::abs(cleanAudio[i]) < 1.0f);
    }
}

TEST_CASE(AdversarialFuzzing, HeadBump_ProcessSample_NaN_Recovery)
{
    tapedb::HeadBumpFilter filter;
    filter.prepare(96000.0);
    filter.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

    float nanOut = filter.processSample(0, std::numeric_limits<float>::quiet_NaN());
    EXPECT_TRUE(std::isnan(nanOut));

    // The very next sample should be clean and finite because state is sanitized
    float cleanOut = filter.processSample(0, 0.5f);
    EXPECT_TRUE(std::isfinite(cleanOut));
    EXPECT_TRUE(std::abs(cleanOut) > 0.0f);
}

TEST_CASE(AdversarialFuzzing, WallaceLinear_NonFinite_Fuzzing_And_Recovery)
{
    tapedb::WallaceLinearFilter filter;
    filter.prepare(96000.0, 512, 2);

    // Provide 128 native FIR taps
    std::vector<float> firTaps(128, 0.0f);
    firTaps[0] = 0.5f;
    firTaps[1] = 0.25f;
    firTaps[2] = 0.125f;
    filter.loadTaps(firTaps, 96000.0);

    // 1. Feed block of NaNs
    constexpr int kBlockSize = 256;
    std::vector<float> nanBuf(kBlockSize, std::numeric_limits<float>::quiet_NaN());
    EXPECT_NO_THROW(filter.process(nanBuf.data(), kBlockSize, 0));

    // 2. Feed 256 samples of valid audio to completely flush the circular buffer (256 samples)
    auto clean = generateSine(1000.0, 96000.0, 512, 0.8f);
    EXPECT_NO_THROW(filter.process(clean.data(), 512, 0));

    // 3. Samples from 256 to 512 MUST be 100% finite and non-poisoned
    for (int i = 256; i < 512; ++i)
    {
        EXPECT_TRUE(std::isfinite(clean[i]));
    }

    // 4. Test denormal input
    std::vector<float> denormBuf(256, 1.0e-35f);
    EXPECT_NO_THROW(filter.process(denormBuf.data(), 256, 0));
    for (float val : denormBuf)
    {
        EXPECT_TRUE(std::isfinite(val));
    }

    // 5. Test huge float input
    std::vector<float> hugeBuf(256, 1.0e30f);
    EXPECT_NO_THROW(filter.process(hugeBuf.data(), 256, 0));
    for (float val : hugeBuf)
    {
        EXPECT_TRUE(std::isfinite(val));
    }
}

TEST_CASE(AdversarialFuzzing, AzimuthAllpass_NonFinite_Fuzzing_And_Recovery)
{
    tapedb::AzimuthAllpass filter;
    filter.prepare(96000.0);
    filter.setAzimuthDelayUs(-11.258f);

    constexpr int kBlockSize = 256;
    std::vector<float> nanL(kBlockSize, std::numeric_limits<float>::quiet_NaN());
    std::vector<float> nanR(kBlockSize, std::numeric_limits<float>::infinity());

    // Filter sanitizes input samples to 0.0f via sanitizeFloat
    EXPECT_NO_THROW(filter.process(nanL.data(), nanR.data(), kBlockSize));

    for (int i = 0; i < kBlockSize; ++i)
    {
        EXPECT_TRUE(std::isfinite(nanL[i]));
        EXPECT_TRUE(std::isfinite(nanR[i]));
    }

    // Next block with clean stereo sine
    auto cleanL = generateSine(440.0, 96000.0, kBlockSize, 0.5f);
    auto cleanR = generateSine(440.0, 96000.0, kBlockSize, 0.5f);
    EXPECT_NO_THROW(filter.process(cleanL.data(), cleanR.data(), kBlockSize));

    for (int i = 0; i < kBlockSize; ++i)
    {
        EXPECT_TRUE(std::isfinite(cleanL[i]));
        EXPECT_TRUE(std::isfinite(cleanR[i]));
    }
}

// ==============================================================================
// 2. Buffer Wrapping & Long Stream Stress (> 1,000,000 samples)
// ==============================================================================

TEST_CASE(AdversarialLongStream, Wallace_CircularBuffer_Wrapping_1M_Samples)
{
    constexpr int kTotalSamples = 1048576; // 2^20 samples
    const auto audioStream = generateMultiTone(96000.0, kTotalSamples);

    tapedb::WallaceLinearFilter filterBlock;
    tapedb::WallaceLinearFilter filterSample;
    filterBlock.prepare(96000.0, 1024, 1);
    filterSample.prepare(96000.0, 1024, 1);

    // Reference FIR taps
    std::vector<float> taps(128, 0.0f);
    for (int i = 0; i < 128; ++i)
    {
        taps[i] = static_cast<float>(std::exp(-static_cast<double>(i) * 0.05) * std::cos(static_cast<double>(i) * 0.2));
    }
    filterBlock.loadTaps(taps, 96000.0);
    filterSample.loadTaps(taps, 96000.0);

    // Stream 1: Process block-by-block with pseudo-random block sizes
    std::vector<float> outputBlock = audioStream;
    const std::vector<int> blockSizes = { 1, 7, 64, 255, 512, 1024 };
    std::mt19937 rng(1337);
    std::uniform_int_distribution<size_t> dist(0, blockSizes.size() - 1);

    int processed = 0;
    while (processed < kTotalSamples)
    {
        int bs = blockSizes[dist(rng)];
        if (processed + bs > kTotalSamples)
            bs = kTotalSamples - processed;

        filterBlock.process(outputBlock.data() + processed, bs, 0);
        processed += bs;
    }

    // Stream 2: Process sample-by-sample
    std::vector<float> outputSample(kTotalSamples);
    for (int i = 0; i < kTotalSamples; ++i)
    {
        outputSample[i] = filterSample.processSample(0, audioStream[i]);
    }

    // Compare Stream 1 vs Stream 2: MUST be bit-identical or within float EPS
    float maxDiff = 0.0f;
    for (int i = 0; i < kTotalSamples; ++i)
    {
        float diff = std::abs(outputBlock[i] - outputSample[i]);
        if (diff > maxDiff) maxDiff = diff;
    }

    EXPECT_NEAR(maxDiff, 0.0f, 1.0e-5f);
}

TEST_CASE(AdversarialLongStream, Azimuth_CircularBuffer_Wrapping_1M_Samples)
{
    constexpr int kTotalSamples = 1048576; // 2^20 samples
    const auto audioStreamL = generateMultiTone(96000.0, kTotalSamples);
    const auto audioStreamR = generateMultiTone(96000.0, kTotalSamples);

    tapedb::AzimuthAllpass filterBlock;
    tapedb::AzimuthAllpass filterSample;
    filterBlock.prepare(96000.0);
    filterSample.prepare(96000.0);
    filterBlock.setAzimuthDelayUs(-15.394f);
    filterSample.setAzimuthDelayUs(-15.394f);

    std::vector<float> outBlockL = audioStreamL;
    std::vector<float> outBlockR = audioStreamR;

    const std::vector<int> blockSizes = { 1, 7, 64, 255, 512, 1024 };
    std::mt19937 rng(42);
    std::uniform_int_distribution<size_t> dist(0, blockSizes.size() - 1);

    int processed = 0;
    while (processed < kTotalSamples)
    {
        int bs = blockSizes[dist(rng)];
        if (processed + bs > kTotalSamples)
            bs = kTotalSamples - processed;

        filterBlock.process(outBlockL.data() + processed, outBlockR.data() + processed, bs);
        processed += bs;
    }

    std::vector<float> outSampleL(kTotalSamples);
    std::vector<float> outSampleR(kTotalSamples);
    for (int i = 0; i < kTotalSamples; ++i)
    {
        outSampleL[i] = filterSample.processSample(0, audioStreamL[i]);
        outSampleR[i] = filterSample.processSample(1, audioStreamR[i]);
    }

    float maxDiffL = 0.0f;
    float maxDiffR = 0.0f;
    for (int i = 0; i < kTotalSamples; ++i)
    {
        maxDiffL = std::max(maxDiffL, std::abs(outBlockL[i] - outSampleL[i]));
        maxDiffR = std::max(maxDiffR, std::abs(outBlockR[i] - outSampleR[i]));
    }

    EXPECT_NEAR(maxDiffL, 0.0f, 1.0e-5f);
    EXPECT_NEAR(maxDiffR, 0.0f, 1.0e-5f);
}

TEST_CASE(AdversarialLongStream, CanaryMemoryOverrunGuard)
{
    constexpr int kCanarySize = 64;
    constexpr int kActiveSize = 512;
    constexpr uint32_t kCanaryValue = 0xDEADBEEF;

    std::vector<uint32_t> rawBuffer(kCanarySize + kActiveSize + kCanarySize);
    for (int i = 0; i < kCanarySize; ++i)
        rawBuffer[i] = kCanaryValue;
    for (int i = kCanarySize + kActiveSize; i < static_cast<int>(rawBuffer.size()); ++i)
        rawBuffer[i] = kCanaryValue;

    float* activePtr = reinterpret_cast<float*>(rawBuffer.data() + kCanarySize);
    for (int i = 0; i < kActiveSize; ++i)
        activePtr[i] = 0.25f;

    tapedb::HeadBumpFilter headBump;
    headBump.prepare(96000.0);
    headBump.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

    tapedb::WallaceLinearFilter wallace;
    wallace.prepare(96000.0, 512, 1);

    tapedb::AzimuthAllpass azimuth;
    azimuth.prepare(96000.0);
    azimuth.setAzimuthDelayUs(-10.0f);

    for (int iter = 0; iter < 100; ++iter)
    {
        headBump.process(activePtr, kActiveSize);
        wallace.process(activePtr, kActiveSize, 0);
        azimuth.processChannel(0, activePtr, kActiveSize);
    }

    // Verify all canaries are untouched
    for (int i = 0; i < kCanarySize; ++i)
    {
        EXPECT_EQ(rawBuffer[i], kCanaryValue);
    }
    for (int i = kCanarySize + kActiveSize; i < static_cast<int>(rawBuffer.size()); ++i)
    {
        EXPECT_EQ(rawBuffer[i], kCanaryValue);
    }
}

// ==============================================================================
// 3. Rapid Parameter Switching on Audio Thread
// ==============================================================================

TEST_CASE(AdversarialParameterSwitching, HeadBump_RapidParameterSweeps)
{
    tapedb::HeadBumpFilter filter;
    filter.prepare(96000.0);

    constexpr int kBlockSize = 64;
    constexpr int kNumBlocks = 3125; // 200,000 samples
    std::mt19937 rng(999);
    std::uniform_real_distribution<float> freqDist(20.0f, 500.0f);
    std::uniform_real_distribution<float> gainDist(-18.0f, 18.0f);
    std::uniform_real_distribution<float> qDist(0.1f, 5.0f);
    const std::vector<double> sampleRates = { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
    std::uniform_int_distribution<size_t> srDist(0, sampleRates.size() - 1);

    const auto continuousAudio = generateMultiTone(96000.0, kNumBlocks * kBlockSize);
    std::vector<float> blockAudio(kBlockSize);
    float maxEnergy = 0.0f;
    int nonFiniteCount = 0;

    for (int b = 0; b < kNumBlocks; ++b)
    {
        float fc = freqDist(rng);
        float gain = gainDist(rng);
        float q = qDist(rng);
        double sr = sampleRates[srDist(rng)];

        std::copy_n(continuousAudio.data() + b * kBlockSize, kBlockSize, blockAudio.data());

        filter.setParameters(fc, gain, q, sr, true);
        filter.process(blockAudio.data(), kBlockSize);

        float blockEnergy = 0.0f;
        for (float s : blockAudio)
        {
            if (!std::isfinite(s))
            {
                ++nonFiniteCount;
            }
            blockEnergy += s * s;
        }
        maxEnergy = std::max(maxEnergy, blockEnergy);
    }

    EXPECT_EQ(nonFiniteCount, 0);
    EXPECT_TRUE(std::isfinite(maxEnergy));
}

TEST_CASE(AdversarialParameterSwitching, Azimuth_RapidDelaySweeps)
{
    tapedb::AzimuthAllpass filter;
    filter.prepare(96000.0);

    constexpr int kBlockSize = 64;
    constexpr int kNumBlocks = 2000;
    std::mt19937 rng(777);
    std::uniform_real_distribution<float> delayDist(-20.0f, 20.0f);

    const auto contL = generateMultiTone(96000.0, kNumBlocks * kBlockSize);
    const auto contR = generateMultiTone(96000.0, kNumBlocks * kBlockSize);
    std::vector<float> left(kBlockSize);
    std::vector<float> right(kBlockSize);
    int nonFiniteCount = 0;

    for (int b = 0; b < kNumBlocks; ++b)
    {
        float delayUs = delayDist(rng);
        std::copy_n(contL.data() + b * kBlockSize, kBlockSize, left.data());
        std::copy_n(contR.data() + b * kBlockSize, kBlockSize, right.data());

        EXPECT_NO_THROW(filter.setAzimuthDelayUs(delayUs));
        EXPECT_NO_THROW(filter.process(left.data(), right.data(), kBlockSize));

        for (int i = 0; i < kBlockSize; ++i)
        {
            if (!std::isfinite(left[i]) || !std::isfinite(right[i]))
            {
                ++nonFiniteCount;
            }
        }
    }
    EXPECT_EQ(nonFiniteCount, 0);
}

TEST_CASE(AdversarialParameterSwitching, Wallace_RapidSampleRateSwitching)
{
    tapedb::WallaceLinearFilter filter;
    filter.prepare(96000.0, 512, 1);

    std::vector<float> taps(128, 0.0f);
    taps[0] = 1.0f;
    filter.loadTaps(taps, 96000.0);

    constexpr int kBlockSize = 64;
    constexpr int kNumBlocks = 1000;
    const std::vector<double> sampleRates = { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
    std::mt19937 rng(555);
    std::uniform_int_distribution<size_t> srDist(0, sampleRates.size() - 1);

    const auto cont = generateMultiTone(96000.0, kNumBlocks * kBlockSize);
    std::vector<float> block(kBlockSize);
    int nonFiniteCount = 0;

    for (int b = 0; b < kNumBlocks; ++b)
    {
        double sr = sampleRates[srDist(rng)];
        filter.prepare(sr, 512, 1);
        std::copy_n(cont.data() + b * kBlockSize, kBlockSize, block.data());
        filter.process(block.data(), kBlockSize, 0);

        for (float val : block)
        {
            if (!std::isfinite(val))
            {
                ++nonFiniteCount;
            }
        }
    }
    EXPECT_EQ(nonFiniteCount, 0);
}

// ==============================================================================
// 4. ADV-M1-001 Binary Tamper Test
// ==============================================================================

TEST_CASE(AdversarialBinaryTamper, Saturation3d_Reject_CorruptedData)
{
    const std::filesystem::path baseDir = std::getenv("TAPEDB_TEST_DIR")
        ? std::filesystem::path(std::getenv("TAPEDB_TEST_DIR"))
        : std::filesystem::path(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getFullPathName().toStdString());
    const std::filesystem::path srcDir = baseDir / "Fostex_R8_Ampex_457_156789.tapedb";
    const std::filesystem::path tempDir = std::filesystem::temp_directory_path() / "tapedb_adversarial" / "tamper_test.tapedb";

    // Setup scratch directory
    std::filesystem::remove_all(tempDir);
    std::filesystem::create_directories(tempDir);

    // Symlink or copy required files except saturation_3d_lut.bin
    for (const auto& entry : std::filesystem::directory_iterator(srcDir))
    {
        if (entry.path().filename() != "saturation_3d_lut.bin")
        {
            std::filesystem::copy(entry.path(), tempDir / entry.path().filename(), std::filesystem::copy_options::overwrite_existing);
        }
    }

    #pragma pack(push, 1)
    struct SatHeader
    {
        char magic[4];
        uint32_t nLevels;
        uint32_t nFreqs;
        float levelMin;
        float levelMax;
    };
    #pragma pack(pop)

    auto writeSatBin = [&](float minVal, float maxVal, const char* magic = "T3DF") {
        SatHeader h;
        std::memcpy(h.magic, magic, 4);
        h.nLevels = 64;
        h.nFreqs = 128;
        h.levelMin = minVal;
        h.levelMax = maxVal;

        std::vector<float> freqs(128, 1000.0f);
        std::vector<float> matrix(64 * 128, 0.0f);

        std::ofstream os((tempDir / "saturation_3d_lut.bin").string(), std::ios::binary);
        os.write(reinterpret_cast<const char*>(&h), sizeof(h));
        os.write(reinterpret_cast<const char*>(freqs.data()), freqs.size() * sizeof(float));
        os.write(reinterpret_cast<const char*>(matrix.data()), matrix.size() * sizeof(float));
        os.close();
    };

    const juce::File pkgFolder(tempDir.string());

    // 1. levelMin = NaN
    writeSatBin(std::numeric_limits<float>::quiet_NaN(), 12.0f);
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    // 2. levelMin = +Inf
    writeSatBin(std::numeric_limits<float>::infinity(), 12.0f);
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    // 3. levelMin = -Inf
    writeSatBin(-std::numeric_limits<float>::infinity(), 12.0f);
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    // 4. levelMax = NaN
    writeSatBin(-24.0f, std::numeric_limits<float>::quiet_NaN());
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    // 5. levelMax = +Inf
    writeSatBin(-24.0f, std::numeric_limits<float>::infinity());
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    // 6. levelMax = -Inf
    writeSatBin(-24.0f, -std::numeric_limits<float>::infinity());
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    // 7. Out of spec values
    writeSatBin(-25.0f, 12.0f);
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    writeSatBin(-24.0f, 13.0f);
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    // 8. Corrupt magic header
    writeSatBin(-24.0f, 12.0f, "T3DX");
    EXPECT_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder), std::runtime_error);

    // 9. Valid file must load cleanly
    writeSatBin(-24.0f, 12.0f, "T3DF");
    EXPECT_NO_THROW(tapedb::TapeDbPackage::loadFromDirectory(pkgFolder));

    // Cleanup
    std::filesystem::remove_all(tempDir);
}

// ==============================================================================
// 5. Multithreaded Processing & RSS Memory Limits
// ==============================================================================

TEST_CASE(AdversarialConcurrency, Concurrent_8Threads_ZeroAllocations_And_ConstantRSS)
{
    constexpr int kNumThreads = 8;
    constexpr int kSamplesPerThread = 1000000;
    constexpr int kBlockSize = 512;

    const size_t rssBefore = getProcessRssBytes();
    g_audioAllocationsCount.store(0);

    auto workerFunc = [](int threadId) {
        (void)threadId;
        tapedb::HeadBumpFilter headBump;
        headBump.prepare(96000.0);
        headBump.setParameters(87.9f, 2.13f, 0.68f, 96000.0, true);

        tapedb::WallaceLinearFilter wallace;
        wallace.prepare(96000.0, kBlockSize, 2);

        tapedb::AzimuthAllpass azimuth;
        azimuth.prepare(96000.0);
        azimuth.setAzimuthDelayUs(-11.258f);

        std::vector<float> left(kBlockSize, 0.25f);
        std::vector<float> right(kBlockSize, 0.25f);

        // Turn on allocation enforcement hook
        t_inAudioProcessing = true;

        int processed = 0;
        while (processed < kSamplesPerThread)
        {
            headBump.process(left.data(), right.data(), kBlockSize);
            wallace.process(left.data(), kBlockSize, 0);
            wallace.process(right.data(), kBlockSize, 1);
            azimuth.process(left.data(), right.data(), kBlockSize);
            processed += kBlockSize;
        }

        t_inAudioProcessing = false;
    };

    std::vector<std::thread> threads;
    threads.reserve(kNumThreads);
    for (int t = 0; t < kNumThreads; ++t)
    {
        threads.emplace_back(workerFunc, t);
    }

    for (auto& th : threads)
    {
        th.join();
    }

    // 1. Verify STRICTLY 0 heap allocations occurred in audio thread!
    EXPECT_EQ(g_audioAllocationsCount.load(), 0ULL);

    // 2. Verify RSS remains constant
    const size_t rssAfter = getProcessRssBytes();
    int64_t rssDelta = static_cast<int64_t>(rssAfter) - static_cast<int64_t>(rssBefore);

    // Allow reasonable memory delta for thread creation overhead (< 1 MB), zero heap allocations in process()
    EXPECT_TRUE(rssDelta < 1024 * 1024);
}

// ==============================================================================
// Main Test Runner
// ==============================================================================

int main(int argc, char* argv[])
{
    return tapedb::test::runAllTests(argc, argv);
}
