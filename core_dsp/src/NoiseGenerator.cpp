#include <tapedb/NoiseGenerator.hpp>

#include <cmath>
#include <algorithm>
#include <numeric>
#include <atomic>
#include <random>

namespace tapedb
{

namespace
{
// Independent initial seeds for xorshift128 across up to 8 channels
constexpr uint32_t kChannelSeeds[8][4] = {
    {0x12345678u, 0x87654321u, 0xabcdef01u, 0x10fedcbau},
    {0xdeadbeefu, 0x01234567u, 0x89abcdefu, 0xfedcba98u},
    {0x31415926u, 0x53589793u, 0x23846264u, 0x33832795u},
    {0x27182818u, 0x28459045u, 0x23536028u, 0x74713526u},
    {0x16180339u, 0x88749894u, 0x84820458u, 0x68343656u},
    {0x00700700u, 0x13371337u, 0x42424242u, 0x99999999u},
    {0xa5a5a5a5u, 0x5a5a5a5au, 0xf0f0f0f0u, 0x0f0f0f0fu},
    {0x12abcdefu, 0x34567890u, 0xdeadc0deu, 0xcafebabeu}
};
} // namespace

NoiseGenerator::NoiseGenerator() noexcept
{
    // Per-instance seeds: tape hiss is independent per track, so parallel plugin
    // instances must not generate identical (coherent) noise sequences.
    static std::atomic<uint32_t> instanceCounter{0x9e3779b9u};
    const uint32_t mix = instanceCounter.fetch_add(0x85ebca6bu, std::memory_order_relaxed)
                         ^ static_cast<uint32_t>(std::random_device{}());
    for (int ch = 0; ch < kMaxChannels; ++ch)
        for (int i = 0; i < 4; ++i)
            prngState_[static_cast<size_t>(ch)][static_cast<size_t>(i)] = kChannelSeeds[ch][i] ^ (mix + static_cast<uint32_t>(ch * 4 + i) * 0x27d4eb2du);
    reset();
}

void NoiseGenerator::reset() noexcept
{
    // Clears filter history only; PRNG seeds persist (instance identity)
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        historyHiss_[static_cast<size_t>(ch)].fill(0.0f);
        historyElec_[static_cast<size_t>(ch)].fill(0.0f);
        historyIdxHiss_[static_cast<size_t>(ch)] = 0;
        historyIdxElec_[static_cast<size_t>(ch)] = 0;
    }
}

void NoiseGenerator::prepare(double sampleRate, int /*maxBlockSize*/, int /*numChannels*/) noexcept
{
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 96000.0;
    reset();
}

void NoiseGenerator::designFirFromPsd(const std::vector<float>& psdVector, std::array<float, kFirTaps>& outTaps, double operatingSampleRateHz) noexcept
{
    outTaps.fill(0.0f);
    if (psdVector.empty())
    {
        outTaps[0] = 1.0f;
        return;
    }

    // 1. Resample the measured PSD (linear bins 0 .. operatingSR/2) onto the
    // host Nyquist grid. Without this axis mapping the measured spectrum would
    // be stretched/compressed whenever host SR differs from the capture SR.
    constexpr int kHalfBins = kFirTaps / 2;
    constexpr int kNumSpectrumPoints = kHalfBins + 1;
    std::array<float, kNumSpectrumPoints> magProfile{};

    const float hostNyquist = static_cast<float>(sampleRate_ * 0.5);
    const float psdNyquist = static_cast<float>((operatingSampleRateHz > 0.0 ? operatingSampleRateHz : 96000.0) * 0.5);
    const float psdLengthFloat = static_cast<float>(psdVector.size() - 1);
    for (int k = 0; k < kNumSpectrumPoints; ++k)
    {
        const float fTarget = (static_cast<float>(k) / static_cast<float>(kHalfBins)) * hostNyquist;
        const float targetIdx = std::min(psdLengthFloat, (fTarget / psdNyquist) * psdLengthFloat);
        const int i0 = static_cast<int>(targetIdx);
        const int i1 = std::min(static_cast<int>(psdVector.size() - 1), i0 + 1);
        const float frac = targetIdx - static_cast<float>(i0);

        const float pLinear = (1.0f - frac) * psdVector[static_cast<size_t>(i0)] + frac * psdVector[static_cast<size_t>(i1)];
        // Filter magnitude is square root of power spectral density
        magProfile[static_cast<size_t>(k)] = std::sqrt(std::max(1.0e-20f, pLinear));
    }

    // 2. Real Inverse Discrete Fourier Transform (IDFT) of symmetric magnitude spectrum
    // X[k] is real and symmetric, X[k] = magProfile[k] for k <= 32, X[64 - k] = magProfile[k]
    constexpr float kTwoPi = 6.283185307179586476925f;
    std::array<float, kFirTaps> irSymmetric{};

    for (int n = 0; n < kFirTaps; ++n)
    {
        double sum = static_cast<double>(magProfile[0]); // DC term
        const double phaseStep = (kTwoPi * static_cast<double>(n)) / static_cast<double>(kFirTaps);

        for (int k = 1; k < kHalfBins; ++k)
        {
            sum += 2.0 * static_cast<double>(magProfile[static_cast<size_t>(k)]) * std::cos(static_cast<double>(k) * phaseStep);
        }
        // Nyquist bin (k = 32)
        sum += static_cast<double>(magProfile[static_cast<size_t>(kHalfBins)]) * std::cos(static_cast<double>(kHalfBins) * phaseStep);

        irSymmetric[static_cast<size_t>(n)] = static_cast<float>(sum / static_cast<double>(kFirTaps));
    }

    // 3. Shift zero-phase center to n = 32 (causal symmetric impulse response) and apply Hann window
    double energySum = 0.0;
    for (int n = 0; n < kFirTaps; ++n)
    {
        const int symIdx = (n - kHalfBins + kFirTaps) % kFirTaps;
        // Hann window: 0.5 * (1 - cos(2*pi*n / (N-1)))
        const float hann = 0.5f * (1.0f - std::cos((kTwoPi * static_cast<float>(n)) / static_cast<float>(kFirTaps - 1)));
        const float tap = irSymmetric[static_cast<size_t>(symIdx)] * hann;
        outTaps[static_cast<size_t>(n)] = tap;
        energySum += static_cast<double>(tap) * static_cast<double>(tap);
    }

    // 4. Normalize filter to strict unit L2 energy: sum(h[n]^2) == 1.0
    const float normFactor = (energySum > 1.0e-24) ? static_cast<float>(1.0 / std::sqrt(energySum)) : 1.0f;
    for (int n = 0; n < kFirTaps; ++n)
    {
        outTaps[static_cast<size_t>(n)] *= normFactor;
    }
}

void NoiseGenerator::configure(const NoiseSpec& spec, double sampleRate, double operatingSampleRateHz) noexcept
{
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 96000.0;

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        const size_t idx = static_cast<size_t>(ch);
        const bool right = (ch % 2 == 1);
        const bool hissMeasured = right ? spec.tapePsdMeasuredR : spec.tapePsdMeasuredL;
        const bool elecMeasured = right ? spec.electronicsPsdMeasuredR : spec.electronicsPsdMeasuredL;
        const bool allowHissChannel = hissMeasured || spec.provenance.empty();
        const bool allowElecChannel = elecMeasured || spec.provenance.empty();
        const auto& hissPsd = right ? (allowHissChannel && !spec.noiseTapeHissPsdR.empty() ? spec.noiseTapeHissPsdR : spec.noiseTapeHissPsd)
                                    : (allowHissChannel && !spec.noiseTapeHissPsdL.empty() ? spec.noiseTapeHissPsdL : spec.noiseTapeHissPsd);
        const auto& elecPsd = right ? (allowElecChannel && !spec.noiseElectronicsPsdR.empty() ? spec.noiseElectronicsPsdR : spec.noiseElectronicsPsd)
                                    : (allowElecChannel && !spec.noiseElectronicsPsdL.empty() ? spec.noiseElectronicsPsdL : spec.noiseElectronicsPsd);
        designFirFromPsd(hissPsd, hissFirTaps_[idx], operatingSampleRateHz);
        designFirFromPsd(elecPsd, elecFirTaps_[idx], operatingSampleRateHz);
    }

    // 2. Set calibrated target linear RMS levels from manifest in dBFS
    tapeRmsLinear_[0] = std::pow(10.0f, spec.tapeRmsDbfsL / 20.0f);
    elecRmsLinear_[0] = std::pow(10.0f, spec.electronicsRmsDbfsL / 20.0f);
    tapeRmsLinear_[1] = std::pow(10.0f, spec.tapeRmsDbfsR / 20.0f);
    elecRmsLinear_[1] = std::pow(10.0f, spec.electronicsRmsDbfsR / 20.0f);

    for (int ch = 2; ch < kMaxChannels; ++ch)
    {
        tapeRmsLinear_[static_cast<size_t>(ch)] = tapeRmsLinear_[static_cast<size_t>(ch % 2)];
        elecRmsLinear_[static_cast<size_t>(ch)] = elecRmsLinear_[static_cast<size_t>(ch % 2)];
    }

    isConfigured_ = true;
    reset();
}

void NoiseGenerator::configure(const TapeDbPackage& package, double sampleRate) noexcept
{
    configure(package.getNoise(), sampleRate, package.getProfile().operatingSampleRateHz);
    if (!package.getNoise().captureValid)
    {
        hissEnabled_ = false;
        electronicsEnabled_ = false;
    }
}

void NoiseGenerator::setHissTrimDb(float trimDb) noexcept
{
    hissTrimDb_ = std::clamp(trimDb, -24.0f, 24.0f);
    hissTrimLinear_ = std::pow(10.0f, hissTrimDb_ / 20.0f);
}

void NoiseGenerator::setElectronicsTrimDb(float trimDb) noexcept
{
    electronicsTrimDb_ = std::clamp(trimDb, -24.0f, 24.0f);
    electronicsTrimLinear_ = std::pow(10.0f, electronicsTrimDb_ / 20.0f);
}

float NoiseGenerator::generateSourceSample(int channel, bool hiss) noexcept
{
    if (!isConfigured_ || levelMultiplier_ <= 1.0e-5f ||
        (hiss ? !hissEnabled_ : !electronicsEnabled_))
    {
        return 0.0f;
    }

    const size_t ch = static_cast<size_t>(std::clamp(channel, 0, kMaxChannels - 1));
    const int noiseChannel = channel + (hiss ? 0 : 4);
    const float white = nextWhiteNoise(noiseChannel);
    auto& history = hiss ? historyHiss_[ch] : historyElec_[ch];
    auto& writePos = hiss ? historyIdxHiss_[ch] : historyIdxElec_[ch];
    const auto& taps = hiss ? hissFirTaps_[ch] : elecFirTaps_[ch];
    history[static_cast<size_t>(writePos)] = white;

    float shaped = 0.0f;
    for (int tap = 0; tap < kFirTaps; ++tap)
    {
        const int readIdx = (writePos - tap + kHistorySize) & kHistoryMask;
        shaped += taps[static_cast<size_t>(tap)] * history[static_cast<size_t>(readIdx)];
    }
    writePos = (writePos + 1) & kHistoryMask;

    const float rms = hiss ? tapeRmsLinear_[ch] : elecRmsLinear_[ch];
    const float trim = hiss ? hissTrimLinear_ : electronicsTrimLinear_;
    const float out = shaped * rms * trim * levelMultiplier_;
    if (!std::isfinite(out))
    {
        history.fill(0.0f);
        writePos = 0;
        return 0.0f;
    }
    return flushDenormal(out);
}

float NoiseGenerator::generateSample(int channel) noexcept
{
    return flushDenormal(generateSourceSample(channel, true) + generateSourceSample(channel, false));
}

void NoiseGenerator::processAddHissChannel(int channel, float* channelData, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0)
        return;
    for (int i = 0; i < numSamples; ++i)
        channelData[i] += generateSourceSample(channel, true);
}

void NoiseGenerator::processAddElectronicsChannel(int channel, float* channelData, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0)
        return;
    for (int i = 0; i < numSamples; ++i)
        channelData[i] += generateSourceSample(channel, false);
}

void NoiseGenerator::processAddChannel(int channel, float* channelData, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || !isConfigured_ || (!hissEnabled_ && !electronicsEnabled_))
        return;

    for (int i = 0; i < numSamples; ++i)
        channelData[i] += generateSample(channel);
}

void NoiseGenerator::processAdd(float* left, float* right, int numSamples) noexcept
{
    if (numSamples <= 0 || !isConfigured_ || (!hissEnabled_ && !electronicsEnabled_))
        return;

    if (left != nullptr)
        processAddChannel(0, left, numSamples);
    if (right != nullptr)
        processAddChannel(1, right, numSamples);
}

void NoiseGenerator::processAdd(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || !isConfigured_ || (!hissEnabled_ && !electronicsEnabled_))
        return;

    const int channelsToProcess = std::min(numChannels, kMaxChannels);
    for (int ch = 0; ch < channelsToProcess; ++ch)
    {
        if (channelData[ch] != nullptr)
            processAddChannel(ch, channelData[ch], numSamples);
    }
}

void NoiseGenerator::processAddHiss(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || !hissEnabled_)
        return;
    const int channelsToProcess = std::min(numChannels, kMaxChannels);
    for (int ch = 0; ch < channelsToProcess; ++ch)
        processAddHissChannel(ch, channelData[ch], numSamples);
}

void NoiseGenerator::processAddElectronics(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || !electronicsEnabled_)
        return;
    const int channelsToProcess = std::min(numChannels, kMaxChannels);
    for (int ch = 0; ch < channelsToProcess; ++ch)
        processAddElectronicsChannel(ch, channelData[ch], numSamples);
}

float NoiseGenerator::getTapeRmsLinear(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return tapeRmsLinear_[static_cast<size_t>(channel)];
    }
    return 0.0f;
}

float NoiseGenerator::getElectronicsRmsLinear(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return elecRmsLinear_[static_cast<size_t>(channel)];
    }
    return 0.0f;
}

} // namespace tapedb
