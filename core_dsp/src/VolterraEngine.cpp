#include <tapedb/VolterraEngine.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace tapedb
{

void VolterraEngine::prepare(double sampleRate, int maxBlockSize)
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 96000.0;
    maxBlockSize_ = std::max(1, maxBlockSize);
    hopSamples_ = std::min(256, maxBlockSize_);
    monoScratch_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
    configured_ = false;
    latencySamples_ = 0;
    reset();
}

void VolterraEngine::reset() noexcept
{
    oversampling_.reset();
    for (auto& overlap : overlap_)
        std::fill(overlap.begin(), overlap.end(), 0.0f);
}

void VolterraEngine::loadFromPackage(const TapeDbPackage& package)
{
    if (package.hasVolterra())
        configure(package.getVolterra());
    else
    {
        configured_ = false;
        latencySamples_ = 0;
    }
}

void VolterraEngine::configure(const VolterraSpec& spec)
{
    configured_ = false;
    latencySamples_ = 0;
    minLevelVu_ = spec.minLevelVu;
    maxLevelVu_ = spec.maxLevelVu;
    const double maxFrequency = std::clamp(static_cast<double>(spec.maxFrequencyHz), 1000.0, sampleRate_ * 0.45);
    int exponent = 0;
    while ((static_cast<double>(1 << exponent) * sampleRate_ * 0.5) <= 3.0 * maxFrequency && exponent < 3)
        ++exponent;

    oversampling_.clearOversamplingStages();
    for (int stage = 0; stage < exponent; ++stage)
        oversampling_.addOversamplingStage(juce::dsp::Oversampling<float>::filterHalfBandFIREquiripple,
                                           0.12f, -80.0f, 0.12f, -80.0f);
    if (exponent == 0)
        oversampling_.addDummyOversamplingStage();
    oversampling_.setUsingIntegerLatency(true);
    oversampling_.initProcessing(static_cast<size_t>(maxBlockSize_));

    const double targetSampleRate = sampleRate_ * static_cast<double>(oversampling_.getOversamplingFactor());
    const int oversampledHop = hopSamples_ * static_cast<int>(oversampling_.getOversamplingFactor());

    auto resampledLength = [&](const std::vector<float>& kernel) {
        return std::max(1, static_cast<int>(std::lround(static_cast<double>(kernel.size()) * targetSampleRate / spec.sourceSampleRateHz)));
    };
    const int maxLength = std::max({resampledLength(spec.h2Left), resampledLength(spec.h3Left),
                                    resampledLength(spec.h2Right), resampledLength(spec.h3Right)});
    if (maxLength > 65536)
        throw std::runtime_error("VolterraEngine: kernel exceeds supported maximum length");
    fftSize_ = 1;
    while (fftSize_ < oversampledHop + maxLength - 1)
        fftSize_ <<= 1;

    forwardFft_ = std::make_unique<juce::dsp::FFT>(static_cast<int>(std::log2(static_cast<double>(fftSize_))));
    inverseFft_ = std::make_unique<juce::dsp::FFT>(static_cast<int>(std::log2(static_cast<double>(fftSize_))));
    fftWork_.assign(static_cast<size_t>(fftSize_), {0.0f, 0.0f});
    blockTail_.assign(static_cast<size_t>(fftSize_), 0.0f);
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        overlap_[static_cast<size_t>(ch)].assign(static_cast<size_t>(fftSize_), 0.0f);
        spectrum2_[static_cast<size_t>(ch)].assign(static_cast<size_t>(fftSize_ / 2 + 1), {0.0f, 0.0f});
        spectrum3_[static_cast<size_t>(ch)].assign(static_cast<size_t>(fftSize_ / 2 + 1), {0.0f, 0.0f});
    }

    configureChannel(0, spec.h2Left, spec.h3Left, spec.sourceSampleRateHz, targetSampleRate);
    configureChannel(1, spec.h2Right, spec.h3Right, spec.sourceSampleRateHz, targetSampleRate);
    latencySamples_ = static_cast<int>(std::lround(oversampling_.getLatencyInSamples()));
    configured_ = true;
    reset();
}

void VolterraEngine::configureChannel(int channel, const std::vector<float>& h2, const std::vector<float>& h3,
                                      double sourceSampleRate, double targetSampleRate)
{
    if (h2.empty() || h3.empty() || sourceSampleRate <= 0.0 || targetSampleRate <= 0.0)
        throw std::runtime_error("VolterraEngine: incomplete or invalid kernel pair");

    auto resample = [&](const std::vector<float>& source) {
        const int length = std::max(1, static_cast<int>(std::lround(static_cast<double>(source.size()) * targetSampleRate / sourceSampleRate)));
        std::vector<float> output(static_cast<size_t>(length), 0.0f);
        const double step = sourceSampleRate / targetSampleRate;
        for (int n = 0; n < length; ++n)
        {
            const double pos = static_cast<double>(n) * step;
            const int i0 = std::clamp(static_cast<int>(pos), 0, static_cast<int>(source.size()) - 1);
            const int i1 = std::min(i0 + 1, static_cast<int>(source.size()) - 1);
            const float frac = static_cast<float>(pos - static_cast<double>(i0));
            output[static_cast<size_t>(n)] = (1.0f - frac) * source[static_cast<size_t>(i0)] + frac * source[static_cast<size_t>(i1)];
        }
        return output;
    };

    const auto kernel2 = resample(h2);
    const auto kernel3 = resample(h3);
    float* work = reinterpret_cast<float*>(fftWork_.data());
    std::fill(work, work + fftSize_, 0.0f);
    std::copy(kernel2.begin(), kernel2.end(), work);
    forwardFft_->performRealOnlyForwardTransform(work, true);
    auto& spectrum2 = spectrum2_[static_cast<size_t>(channel)];
    for (size_t k = 0; k < spectrum2.size(); ++k)
        spectrum2[k] = fftWork_[k];

    std::fill(work, work + fftSize_, 0.0f);
    std::copy(kernel3.begin(), kernel3.end(), work);
    forwardFft_->performRealOnlyForwardTransform(work, true);
    auto& spectrum3 = spectrum3_[static_cast<size_t>(channel)];
    for (size_t k = 0; k < spectrum3.size(); ++k)
        spectrum3[k] = fftWork_[k];
}

void VolterraEngine::processChannel(int channel, float* samples, int numSamples) noexcept
{
    const int factor = static_cast<int>(oversampling_.getOversamplingFactor());
    const int total = numSamples;
    const int hop = hopSamples_ * factor;
    auto& overlap = overlap_[static_cast<size_t>(channel)];
    const int sourceChannel = masterMode_ ? 0 : channel;
    const auto& spectrum2 = spectrum2_[static_cast<size_t>(sourceChannel)];
    const auto& spectrum3 = spectrum3_[static_cast<size_t>(sourceChannel)];
    float* work = reinterpret_cast<float*>(fftWork_.data());

    for (int offset = 0; offset < total; offset += hop)
    {
        const int count = std::min(hop, total - offset);
        std::fill(work, work + fftSize_, 0.0f);
        for (int n = 0; n < count; ++n)
        {
            const float x = samples[offset + n];
            work[n] = x * x;
        }
        forwardFft_->performRealOnlyForwardTransform(work, true);
        for (size_t k = 0; k < spectrum2.size(); ++k)
            fftWork_[k] *= spectrum2[k];
        inverseFft_->performRealOnlyInverseTransform(work);
        for (int n = 0; n < fftSize_; ++n)
            blockTail_[static_cast<size_t>(n)] = work[n];

        std::fill(work, work + fftSize_, 0.0f);
        for (int n = 0; n < count; ++n)
        {
            const float x = samples[offset + n];
            work[n] = x * x * x;
        }
        forwardFft_->performRealOnlyForwardTransform(work, true);
        for (size_t k = 0; k < spectrum3.size(); ++k)
            fftWork_[k] *= spectrum3[k];
        inverseFft_->performRealOnlyInverseTransform(work);
        for (int n = 0; n < fftSize_; ++n)
            blockTail_[static_cast<size_t>(n)] += work[n];

        for (int n = 0; n < count; ++n)
            samples[offset + n] = samples[offset + n] + blockTail_[static_cast<size_t>(n)] + overlap[static_cast<size_t>(n)];
        for (int n = 0; n < fftSize_ - count; ++n)
            overlap[static_cast<size_t>(n)] = overlap[static_cast<size_t>(n + count)] + blockTail_[static_cast<size_t>(n + count)];
        std::fill(overlap.begin() + (fftSize_ - count), overlap.end(), 0.0f);
    }
}

void VolterraEngine::process(float* left, float* right, int numSamples) noexcept
{
    if (!configured_ || numSamples <= 0 || left == nullptr)
        return;
    if (right == nullptr)
    {
        std::fill(monoScratch_.begin(), monoScratch_.begin() + numSamples, 0.0f);
        right = monoScratch_.data();
    }
    float* pointers[kMaxChannels] = {left, right};
    process(pointers, kMaxChannels, numSamples);
}

void VolterraEngine::process(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (!configured_ || channelData == nullptr || numSamples <= 0 || channelData[0] == nullptr)
        return;
    if (numChannels < 2 || channelData[1] == nullptr)
    {
        std::fill(monoScratch_.begin(), monoScratch_.begin() + numSamples, 0.0f);
        float* pointers[kMaxChannels] = {channelData[0], monoScratch_.data()};
        juce::dsp::AudioBlock<float> input(pointers, 2u, static_cast<size_t>(numSamples));
        auto oversampled = oversampling_.processSamplesUp(input);
        processChannel(0, oversampled.getChannelPointer(0), static_cast<int>(oversampled.getNumSamples()));
        processChannel(1, oversampled.getChannelPointer(1), static_cast<int>(oversampled.getNumSamples()));
        juce::dsp::AudioBlock<float> output(pointers, 2u, static_cast<size_t>(numSamples));
        oversampling_.processSamplesDown(output);
        return;
    }

    float* pointers[kMaxChannels] = {channelData[0], channelData[1]};
    juce::dsp::AudioBlock<float> input(pointers, 2u, static_cast<size_t>(numSamples));
    auto oversampled = oversampling_.processSamplesUp(input);
    processChannel(0, oversampled.getChannelPointer(0), static_cast<int>(oversampled.getNumSamples()));
    processChannel(1, oversampled.getChannelPointer(1), static_cast<int>(oversampled.getNumSamples()));
    juce::dsp::AudioBlock<float> output(pointers, 2u, static_cast<size_t>(numSamples));
    oversampling_.processSamplesDown(output);
}

} // namespace tapedb
