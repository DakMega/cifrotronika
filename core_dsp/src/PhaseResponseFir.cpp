#include <tapedb/PhaseResponseFir.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace tapedb
{

namespace
{

void radix2Fft(std::vector<std::complex<float>>& values, bool inverse)
{
    const size_t size = values.size();
    if (size <= 1)
        return;

    for (size_t i = 1, j = 0; i < size; ++i)
    {
        size_t bit = size >> 1U;
        while (j & bit)
        {
            j ^= bit;
            bit >>= 1U;
        }
        j ^= bit;
        if (i < j)
            std::swap(values[i], values[j]);
    }

    const double sign = inverse ? 1.0 : -1.0;
    const double angleStep = sign * 2.0 * std::numbers::pi / static_cast<double>(size);
    std::vector<std::complex<double>> twiddles(size / 2U);
    for (size_t j = 0; j < twiddles.size(); ++j)
    {
        const double angle = angleStep * static_cast<double>(j);
        twiddles[j] = std::complex<double>(std::cos(angle), std::sin(angle));
    }

    for (size_t length = 2; length <= size; length <<= 1U)
    {
        for (size_t offset = 0; offset < size; offset += length)
        {
            for (size_t j = 0; j < length / 2U; ++j)
            {
                const auto even = values[offset + j];
                const auto odd = std::complex<float>(
                    std::complex<double>(values[offset + j + length / 2U]) * twiddles[j * (size / length)]);
                values[offset + j] = even + odd;
                values[offset + j + length / 2U] = even - odd;
            }
        }
    }

    if (inverse)
    {
        const float scale = 1.0f / static_cast<float>(size);
        for (auto& value : values)
            value *= scale;
    }
}

float interpolateDb(const std::vector<float>& frequencies, const std::vector<float>& magnitudes, float frequency)
{
    if (frequencies.empty() || magnitudes.empty())
        return 0.0f;
    if (frequencies.size() == 1)
        return magnitudes.front();
    if (frequency <= frequencies.front())
        return magnitudes.front();
    if (frequency >= frequencies.back())
        return magnitudes.back();

    const auto upper = std::lower_bound(frequencies.begin(), frequencies.end(), frequency);
    const size_t index = static_cast<size_t>(upper - frequencies.begin());
    const float lowerFrequency = frequencies[index - 1U];
    const float upperFrequency = frequencies[index];
    const float fraction = upperFrequency > lowerFrequency
        ? std::clamp((frequency - lowerFrequency) / (upperFrequency - lowerFrequency), 0.0f, 1.0f)
        : 0.0f;
    return magnitudes[index - 1U] * (1.0f - fraction) + magnitudes[index] * fraction;
}

const std::vector<float>& channelMagnitude(const GroundTruthFanStep& step, int channel)
{
    if (channel == 0 && !step.magLeftNorm.empty())
        return step.magLeftNorm;
    if (channel == 1 && !step.magRightNorm.empty())
        return step.magRightNorm;
    if (!step.magStereoNorm.empty())
        return step.magStereoNorm;
    return channel == 0 ? step.magLeftNorm : step.magRightNorm;
}

std::vector<float> magnitudeGridForLevel(const TapeDbPackage& package, int channel, float levelVu,
                                         int fftSize, double sourceSampleRate)
{
    std::vector<float> result(static_cast<size_t>(fftSize / 2 + 1), 0.0f);
    const float nyquist = static_cast<float>(sourceSampleRate * 0.5);

    if (package.hasGroundTruthCurves())
    {
        const auto& curves = package.getGroundTruthCurves();
        if (curves.frequencies.empty() || curves.steps.empty())
            return {};
        for (const auto& step : curves.steps)
        {
            const auto& magnitudes = channelMagnitude(step, channel);
            if (magnitudes.size() != curves.frequencies.size())
                return {};
        }

        const GroundTruthFanStep* lower = &curves.steps.front();
        const GroundTruthFanStep* upper = &curves.steps.back();
        if (levelVu <= lower->levelVu)
            upper = lower;
        else if (levelVu >= curves.steps.back().levelVu)
            lower = upper;
        else
        {
            for (const auto& step : curves.steps)
            {
                if (step.levelVu <= levelVu)
                    lower = &step;
                if (step.levelVu >= levelVu)
                {
                    upper = &step;
                    break;
                }
            }
        }
        const float levelFraction = upper->levelVu > lower->levelVu
            ? std::clamp((levelVu - lower->levelVu) / (upper->levelVu - lower->levelVu), 0.0f, 1.0f)
            : 0.0f;
        const auto& lowerMagnitude = channelMagnitude(*lower, channel);
        const auto& upperMagnitude = channelMagnitude(*upper, channel);
        for (int bin = 0; bin <= fftSize / 2; ++bin)
        {
            const float frequency = static_cast<float>(bin) * nyquist / static_cast<float>(fftSize / 2);
            const float lowerDb = interpolateDb(curves.frequencies, lowerMagnitude, frequency);
            const float upperDb = interpolateDb(curves.frequencies, upperMagnitude, frequency);
            result[static_cast<size_t>(bin)] = lowerDb * (1.0f - levelFraction) + upperDb * levelFraction;
        }
        return result;
    }

    if (package.hasLinearResponse())
    {
        const auto& linear = package.getLinearResponse();
        const auto& magnitudes = channel == 0 ? linear.magnitudeDbL : linear.magnitudeDbR;
        if (linear.freqs.empty() || magnitudes.size() != linear.freqs.size())
            return {};
        for (int bin = 0; bin <= fftSize / 2; ++bin)
        {
            const float frequency = static_cast<float>(bin) * nyquist / static_cast<float>(fftSize / 2);
            result[static_cast<size_t>(bin)] = interpolateDb(linear.freqs, magnitudes, frequency);
        }
        return result;
    }

    return {};
}

std::vector<std::complex<float>> minimumPhaseSpectrum(const std::vector<float>& magnitudeDb)
{
    const size_t size = (magnitudeDb.size() - 1U) * 2U;
    std::vector<std::complex<float>> logSpectrum(size);
    for (size_t bin = 0; bin < magnitudeDb.size(); ++bin)
    {
        const float linearMagnitude = std::pow(10.0f, std::clamp(magnitudeDb[bin], -100.0f, 25.0f) * 0.05f);
        logSpectrum[bin] = std::complex<float>(std::log(std::max(linearMagnitude, 1.0e-6f)), 0.0f);
    }
    for (size_t bin = 1; bin < magnitudeDb.size() - 1U; ++bin)
        logSpectrum[size - bin] = logSpectrum[bin];

    radix2Fft(logSpectrum, true);
    std::vector<std::complex<float>> folded(size, std::complex<float>(0.0f, 0.0f));
    folded[0] = std::complex<float>(logSpectrum[0].real(), 0.0f);
    for (size_t bin = 1; bin < size / 2U; ++bin)
        folded[bin] = std::complex<float>(2.0f * logSpectrum[bin].real(), 0.0f);
    folded[size / 2U] = std::complex<float>(logSpectrum[size / 2U].real(), 0.0f);

    radix2Fft(folded, false);
    for (auto& value : folded)
        value = std::exp(value);
    return folded;
}

constexpr float kMinimumPhaseConfidence = 0.05f;
constexpr float kMinimumPhaseMagnitude = 1.0e-8f;
constexpr float kActiveTapThreshold = 1.0e-7f;

bool interpolateInvalidBins(std::vector<std::complex<float>>& spectrum,
                            const std::vector<bool>& valid)
{
    size_t previousValid = 0;
    bool havePreviousValid = false;
    for (size_t bin = 0; bin < valid.size(); ++bin)
    {
        if (!valid[bin])
            continue;
        if (!havePreviousValid)
        {
            std::fill(spectrum.begin(), spectrum.begin() + static_cast<std::ptrdiff_t>(bin),
                      spectrum[bin]);
        }
        else
        {
            const auto lower = spectrum[previousValid];
            const auto upper = spectrum[bin];
            const float span = static_cast<float>(bin - previousValid);
            for (size_t invalid = previousValid + 1U; invalid < bin; ++invalid)
            {
                const float fraction = static_cast<float>(invalid - previousValid) / span;
                spectrum[invalid] = lower * (1.0f - fraction) + upper * fraction;
            }
        }
        previousValid = bin;
        havePreviousValid = true;
    }

    if (!havePreviousValid)
        return false;
    std::fill(spectrum.begin() + static_cast<std::ptrdiff_t>(previousValid + 1U),
              spectrum.end(), spectrum[previousValid]);
    return true;
}

std::vector<float> linearShift(const std::vector<float>& source, int shift)
{
    if (shift >= 0)
    {
        std::vector<float> shifted(source.size() + static_cast<size_t>(shift), 0.0f);
        std::copy(source.begin(), source.end(), shifted.begin() + shift);
        return shifted;
    }

    const size_t offset = static_cast<size_t>(-shift);
    if (offset >= source.size())
        return {};
    std::vector<float> shifted(source.size() - offset, 0.0f);
    std::copy(source.begin() + static_cast<std::ptrdiff_t>(offset), source.end(), shifted.begin());
    return shifted;
}

double modifiedBesselI0(double x)
{
    // The Kaiser beta is 8.6, so this positive, rapidly convergent series is
    // sufficient without relying on optional standard-library special math.
    double term = 1.0;
    double sum = 1.0;
    const double quarterSquare = x * x * 0.25;
    for (int k = 1; k < 64; ++k)
    {
        term *= quarterSquare / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term <= sum * 1.0e-16)
            break;
    }
    return sum;
}

std::vector<float> resampleImpulse(const std::vector<float>& source, double sourceRate, double hostRate, int hostSize)
{
    if (hostSize <= 0)
        return {};
    std::vector<float> output(static_cast<size_t>(hostSize), 0.0f);
    if (source.empty() || !std::isfinite(sourceRate) || !std::isfinite(hostRate) ||
        sourceRate <= 0.0 || hostRate <= 0.0)
        return output;

    constexpr int halfWidth = 16;
    constexpr double kaiserBeta = 8.6;
    constexpr int maxTaps = 2 * halfWidth;
    const double kaiserNormalization = modifiedBesselI0(kaiserBeta);
    const double cutoff = std::min(1.0, hostRate / sourceRate);
    const double step = sourceRate / hostRate;

    for (int n = 0; n < hostSize; ++n)
    {
        const double position = static_cast<double>(n) * step;
        const int first = static_cast<int>(std::ceil(position - static_cast<double>(halfWidth)));
        const int last = static_cast<int>(std::floor(position + static_cast<double>(halfWidth)));
        std::array<int, maxTaps> indices{};
        std::array<double, maxTaps> weights{};
        int tapCount = 0;
        double weightSum = 0.0;

        for (int k = first; k <= last && tapCount < maxTaps; ++k)
        {
            const double distance = static_cast<double>(k) - position;
            const double normalizedDistance = distance / static_cast<double>(halfWidth);
            if (std::abs(normalizedDistance) >= 1.0)
                continue; // Zero-valued endpoints keep the kernel at no more than 32 taps.

            const double sincArgument = cutoff * distance;
            const double sinc = std::abs(sincArgument) < 1.0e-12
                ? 1.0
                : std::sin(std::numbers::pi * sincArgument) / (std::numbers::pi * sincArgument);
            const double window = modifiedBesselI0(
                kaiserBeta * std::sqrt(std::max(0.0, 1.0 - normalizedDistance * normalizedDistance))) /
                kaiserNormalization;
            const double weight = cutoff * sinc * window;
            indices[static_cast<size_t>(tapCount)] = k;
            weights[static_cast<size_t>(tapCount)] = weight;
            weightSum += weight;
            ++tapCount;
        }

        if (std::abs(weightSum) < 1.0e-12)
            continue;
        double sample = 0.0;
        for (int tap = 0; tap < tapCount; ++tap)
        {
            const int k = indices[static_cast<size_t>(tap)];
            if (k < 0 || k >= static_cast<int>(source.size()))
                continue; // Zero padding at both edges.
            sample += source[static_cast<size_t>(k)] * weights[static_cast<size_t>(tap)];
        }
        // A unit-sum kernel preserves interpolated sample values, but resampling
        // an impulse response also changes its coefficient density by host/source.
        // Compensate by source/host so the IR DTFT, including DC, stays invariant.
        output[static_cast<size_t>(n)] = static_cast<float>(sample / weightSum * step);
    }
    return output;
}

size_t impulsePeak(const std::vector<float>& impulse)
{
    return static_cast<size_t>(std::max_element(impulse.begin(), impulse.end(),
        [](float a, float b) { return std::abs(a) < std::abs(b); }) - impulse.begin());
}

} // namespace

PhaseResponseFir::PhaseResponseFir()
{
    prepare(48000.0, 512, 2);
}

void PhaseResponseFir::prepare(double sampleRate, int maxBlockSize, int numChannels)
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    maxBlockSize_ = std::max(1, maxBlockSize);
    numChannels_ = std::clamp(numChannels, 1, kMaxChannels);
    envelopeAlpha_ = static_cast<float>(std::exp(-1.0 / (sampleRate_ * 0.0417791)));
    weightAlpha_ = static_cast<float>(std::exp(-static_cast<double>(kConvolutionBlockSize) / (sampleRate_ * 0.020)));

    loaded_ = false;
    levels_.clear();
    alignedTaps_ = {};
    spectra_ = {};
    anchors_.fill(0);
    runtimeAnchors_.fill(0);
    convolutionLengths_.fill(1);
    filterLength_ = 0;
    convolutionLength_ = 0;
    numPartitions_ = 0;
    for (auto& state : states_)
    {
        state.input.assign(static_cast<size_t>(kConvolutionBlockSize), 0.0f);
        state.output.assign(static_cast<size_t>(kConvolutionBlockSize), 0.0f);
        state.work.assign(static_cast<size_t>(2 * kConvolutionBlockSize), std::complex<float>(0.0f, 0.0f));
        state.inputSpectrum.assign(static_cast<size_t>(2 * kConvolutionBlockSize), std::complex<float>(0.0f, 0.0f));
        state.accumulated.assign(static_cast<size_t>(2 * kConvolutionBlockSize), 0.0f);
        state.anchorDelay.clear();
        state.anchorWritePosition = 0;
        state.anchorMask = 0;
        state.overlap.clear();
        state.spectrum.clear();
        state.inputPosition = 0;
        state.outputPosition = 0;
        state.outputCount = 0;
        state.lowerLevel = 0;
        state.upperLevel = 0;
        state.levelVu = -120.0f;
        state.envelope = 0.0f;
        state.interpolationWeight = 0.0f;
    }
}

void PhaseResponseFir::reset() noexcept
{
    for (auto& state : states_)
    {
        std::fill(state.input.begin(), state.input.end(), 0.0f);
        std::fill(state.output.begin(), state.output.end(), 0.0f);
        std::fill(state.overlap.begin(), state.overlap.end(), 0.0f);
        std::fill(state.work.begin(), state.work.end(), std::complex<float>(0.0f, 0.0f));
        std::fill(state.inputSpectrum.begin(), state.inputSpectrum.end(), std::complex<float>(0.0f, 0.0f));
        std::fill(state.accumulated.begin(), state.accumulated.end(), 0.0f);
        std::fill(state.anchorDelay.begin(), state.anchorDelay.end(), 0.0f);
        state.anchorWritePosition = 0;
        std::fill(state.spectrum.begin(), state.spectrum.end(), std::complex<float>(0.0f, 0.0f));
        state.inputPosition = 0;
        state.outputPosition = 0;
        state.outputCount = 0;
        state.lowerLevel = 0;
        state.upperLevel = 0;
        state.levelVu = -120.0f;
        state.envelope = 0.0f;
        state.interpolationWeight = 0.0f;
    }
}

void PhaseResponseFir::loadFromPackage(const TapeDbPackage& package)
{
    loaded_ = false;
    levels_.clear();
    alignedTaps_ = {};
    spectra_ = {};
    anchors_.fill(0);
    runtimeAnchors_.fill(0);
    convolutionLengths_.fill(1);
    filterLength_ = 0;
    convolutionLength_ = 0;
    numPartitions_ = 0;
    reset();

    if (!package.hasPhaseResponse())
        return;
    const auto& phase = package.getPhaseResponse();
    if (phase.levelsVu.empty() || phase.channelData[0].records.size() !=
            phase.levelsVu.size() * static_cast<size_t>(phase.frequencyBins) ||
        phase.channelData[1].records.size() !=
            phase.levelsVu.size() * static_cast<size_t>(phase.frequencyBins))
        return;

    levels_ = phase.levelsVu;
    nominal0vuRmsDbfs_ = package.getCalibration().nominal0vuRmsDbfs;
    const int sourceSize = phase.fftSize;
    const double sourceRate = static_cast<double>(phase.sampleRateHz);

    std::array<std::vector<std::vector<float>>, kMaxChannels> hostImpulses;
    for (int channel = 0; channel < kMaxChannels; ++channel)
    {
        const size_t ch = static_cast<size_t>(channel);
        const auto& bulkDelays = phase.bulkDelaySamples[ch];
        const float mostNegativeBulkDelay = *std::min_element(bulkDelays.begin(), bulkDelays.end());
        const double negativeDelayGuard = std::max(0.0, std::ceil(-static_cast<double>(mostNegativeBulkDelay)));
        if (negativeDelayGuard > 262144.0)
            throw std::runtime_error("PhaseResponseFir: negative bulk delay exceeds supported maximum length");
        const int negativeDelayGuardSamples = static_cast<int>(negativeDelayGuard);
        const int baseAnchor = phase.alignedLatencySamples[ch] + negativeDelayGuardSamples;
        int sourceAnchor = baseAnchor;
        std::vector<std::vector<float>> unwrappedImpulses;
        unwrappedImpulses.reserve(levels_.size());

        for (size_t level = 0; level < levels_.size(); ++level)
        {
            const auto magnitudeDb = magnitudeGridForLevel(package, channel, levels_[level], sourceSize, sourceRate);
            if (magnitudeDb.size() != static_cast<size_t>(sourceSize / 2 + 1) ||
                !std::all_of(magnitudeDb.begin(), magnitudeDb.end(), [](float value) { return std::isfinite(value); }))
            {
                loaded_ = false;
                return;
            }
            const size_t binCount = static_cast<size_t>(sourceSize / 2 + 1);
            std::vector<std::complex<float>> response(binCount);
            std::vector<bool> valid(binCount, false);
            const float bulkDelay = bulkDelays[level];
            for (int bin = 0; bin <= sourceSize / 2; ++bin)
            {
                const auto& record = phase.channelData[ch].records[level * static_cast<size_t>(phase.frequencyBins) +
                                                                  static_cast<size_t>(bin)];
                const float phaseMagnitude = std::hypot(record.real, record.imag);
                const std::complex<float> unitPhase = phaseMagnitude > kMinimumPhaseMagnitude
                    ? std::complex<float>(record.real / phaseMagnitude, record.imag / phaseMagnitude)
                    : std::complex<float>(1.0f, 0.0f);
                const float bulkAngle = -2.0f * static_cast<float>(std::numbers::pi) *
                                        static_cast<float>(bin) * bulkDelay / static_cast<float>(sourceSize);
                response[static_cast<size_t>(bin)] =
                    std::polar(std::pow(10.0f, std::clamp(magnitudeDb[static_cast<size_t>(bin)],
                                                         -100.0f, 25.0f) * 0.05f),
                               bulkAngle) * unitPhase;
                valid[static_cast<size_t>(bin)] = std::isfinite(record.confidence) &&
                    record.confidence > kMinimumPhaseConfidence &&
                    std::isfinite(phaseMagnitude) && phaseMagnitude > kMinimumPhaseMagnitude;
            }

            if (!interpolateInvalidBins(response, valid))
            {
                const auto minimumPhase = minimumPhaseSpectrum(magnitudeDb);
                std::copy_n(minimumPhase.begin(), binCount, response.begin());
            }
            response[0] = std::complex<float>(response[0].real(), 0.0f);
            response[binCount - 1U] = std::complex<float>(response[binCount - 1U].real(), 0.0f);
            response.resize(static_cast<size_t>(sourceSize));
            for (int bin = 1; bin < sourceSize / 2; ++bin)
                response[static_cast<size_t>(sourceSize - bin)] = std::conj(response[static_cast<size_t>(bin)]);

            radix2Fft(response, true);
            std::vector<float> impulse(static_cast<size_t>(sourceSize));
            for (int n = 0; n < sourceSize; ++n)
                impulse[static_cast<size_t>(n)] = response[static_cast<size_t>(n)].real();

            // The sidecar is circularly peak-aligned. Its aligned latency plus
            // the negative bulk-delay guard is pre-roll stored at the end of the
            // circular IFFT. Unwrap that complete common pre-roll into negative
            // time before applying the common linear anchor shift.
            std::vector<float> unwrapped(static_cast<size_t>(sourceSize + baseAnchor), 0.0f);
            const int negativeStart = sourceSize - baseAnchor;
            for (int n = 0; n < sourceSize; ++n)
            {
                const int target = n < negativeStart
                    ? n + baseAnchor
                    : n - sourceSize + baseAnchor;
                unwrapped[static_cast<size_t>(target)] = impulse[static_cast<size_t>(n)];
            }
            const int signedPeak = static_cast<int>(impulsePeak(unwrapped)) - baseAnchor;
            sourceAnchor = std::max(sourceAnchor, signedPeak);
            unwrappedImpulses.push_back(std::move(unwrapped));
        }

        int maximumSourceLength = 0;
        for (const auto& impulse : unwrappedImpulses)
        {
            const int shift = sourceAnchor - static_cast<int>(impulsePeak(impulse));
            maximumSourceLength = std::max(maximumSourceLength,
                static_cast<int>(static_cast<long long>(impulse.size()) + shift));
        }
        const double resampledLength = static_cast<double>(maximumSourceLength) * sampleRate_ / sourceRate;
        if (resampledLength > 262144.0)
            throw std::runtime_error("PhaseResponseFir: resampled impulse exceeds supported maximum length");
        const int initialHostAnchor = static_cast<int>(std::lround(static_cast<double>(sourceAnchor) * sampleRate_ / sourceRate));
        const int hostSize = std::max({16, static_cast<int>(std::lround(resampledLength)), initialHostAnchor + 1});
        if (hostSize > 262144)
            throw std::runtime_error("PhaseResponseFir: resampled impulse exceeds supported maximum length");

        hostImpulses[ch].reserve(levels_.size());
        for (const auto& sourceImpulse : unwrappedImpulses)
        {
            const int shift = sourceAnchor - static_cast<int>(impulsePeak(sourceImpulse));
            hostImpulses[ch].push_back(resampleImpulse(linearShift(sourceImpulse, shift), sourceRate, sampleRate_, hostSize));
        }

        int finalHostAnchor = initialHostAnchor;
        for (const auto& impulse : hostImpulses[ch])
            finalHostAnchor = std::max(finalHostAnchor, static_cast<int>(impulsePeak(impulse)));
        for (auto& impulse : hostImpulses[ch])
        {
            const int shift = finalHostAnchor - static_cast<int>(impulsePeak(impulse));
            impulse = linearShift(impulse, shift);
        }
        anchors_[ch] = finalHostAnchor;
    }

    filterLength_ = 0;
    for (int channel = 0; channel < kMaxChannels; ++channel)
    {
        const size_t ch = static_cast<size_t>(channel);
        for (const auto& impulse : hostImpulses[ch])
        {
            int lastActive = anchors_[ch];
            for (int n = static_cast<int>(impulse.size()) - 1; n >= 0; --n)
            {
                if (std::abs(impulse[static_cast<size_t>(n)]) > kActiveTapThreshold)
                {
                    lastActive = std::max(lastActive, n);
                    break;
                }
            }
            filterLength_ = std::max(filterLength_, lastActive + 1);
        }
    }
    filterLength_ = std::max(1, filterLength_);
    for (int channel = 0; channel < kMaxChannels; ++channel)
    {
        const size_t ch = static_cast<size_t>(channel);
        runtimeAnchors_[ch] = filterLength_;
        for (const auto& impulse : hostImpulses[ch])
        {
            const auto firstActive = std::find_if(impulse.begin(), impulse.end(),
                [](float value) { return std::abs(value) > kActiveTapThreshold; });
            if (firstActive != impulse.end())
                runtimeAnchors_[ch] = std::min(runtimeAnchors_[ch],
                    static_cast<int>(firstActive - impulse.begin()));
        }
        if (runtimeAnchors_[ch] == filterLength_)
            runtimeAnchors_[ch] = anchors_[ch];
        convolutionLengths_[ch] = std::max(1, filterLength_ - runtimeAnchors_[ch]);
    }
    convolutionLength_ = std::max(convolutionLengths_[0], convolutionLengths_[1]);
    numPartitions_ = (convolutionLength_ + kPartitionSize - 1) / kPartitionSize;

    for (int channel = 0; channel < kMaxChannels; ++channel)
    {
        const size_t ch = static_cast<size_t>(channel);
        alignedTaps_[ch].clear();
        spectra_[ch].clear();
        for (auto& impulse : hostImpulses[ch])
        {
            impulse.resize(static_cast<size_t>(filterLength_), 0.0f);
            alignedTaps_[ch].push_back(impulse);
            // The reference-peak anchor defines reported latency. Convolution
            // starts at the first active tap so guarded pre-ring before that
            // peak remains in the runtime kernel instead of being discarded.
            std::vector<float> runtimeTaps(static_cast<size_t>(convolutionLength_), 0.0f);
            std::copy(impulse.begin() + runtimeAnchors_[ch], impulse.end(), runtimeTaps.begin());
            std::vector<std::complex<float>> levelSpectrum(static_cast<size_t>(numPartitions_ * (2 * kConvolutionBlockSize)));
            for (int partition = 0; partition < numPartitions_; ++partition)
            {
                auto& work = states_[ch].work;
                std::fill(work.begin(), work.end(), std::complex<float>(0.0f, 0.0f));
                const int start = partition * kPartitionSize;
                const int count = std::min(kPartitionSize, convolutionLength_ - start);
                for (int n = 0; n < count; ++n)
                    work[static_cast<size_t>(n)] = std::complex<float>(runtimeTaps[static_cast<size_t>(start + n)], 0.0f);
                fft_.perform(work.data(), work.data(), false);
                std::copy(work.begin(), work.end(),
                          levelSpectrum.begin() + static_cast<std::ptrdiff_t>(partition * (2 * kConvolutionBlockSize)));
            }
            spectra_[ch].push_back(std::move(levelSpectrum));
        }
        auto& state = states_[ch];
        state.overlap.assign(static_cast<size_t>(convolutionLength_ + kConvolutionBlockSize), 0.0f);
        state.spectrum.assign(static_cast<size_t>(numPartitions_ * (2 * kConvolutionBlockSize)),
                              std::complex<float>(0.0f, 0.0f));
        const int maximumAnchor = std::max(runtimeAnchors_[ch], runtimeAnchors_[0]);
        size_t anchorCapacity = 1;
        while (anchorCapacity < static_cast<size_t>(maximumAnchor + 1))
            anchorCapacity <<= 1U;
        state.anchorDelay.assign(anchorCapacity, 0.0f);
        state.anchorMask = anchorCapacity - 1;
        state.anchorWritePosition = 0;
    }

    loaded_ = true;
    reset();
}

int PhaseResponseFir::sourceChannel(int channel) const noexcept
{
    if (flattestChannel_)
        return 0;
    return std::clamp(channel, 0, kMaxChannels - 1);
}

void PhaseResponseFir::updateLevelWeights(int channel) noexcept
{
    auto& state = states_[static_cast<size_t>(channel)];
    const float level = state.levelVu;
    if (levels_.empty())
        return;
    if (level <= levels_.front())
    {
        state.lowerLevel = 0;
        state.upperLevel = 0;
        state.interpolationWeight = 0.0f;
        return;
    }
    if (level >= levels_.back())
    {
        state.lowerLevel = static_cast<int>(levels_.size()) - 1;
        state.upperLevel = state.lowerLevel;
        state.interpolationWeight = 0.0f;
        return;
    }

    const auto upper = std::upper_bound(levels_.begin(), levels_.end(), level);
    state.upperLevel = static_cast<int>(upper - levels_.begin());
    state.lowerLevel = state.upperLevel - 1;
    const float lowerLevel = levels_[static_cast<size_t>(state.lowerLevel)];
    const float upperLevel = levels_[static_cast<size_t>(state.upperLevel)];
    const float target = upperLevel > lowerLevel ? std::clamp((level - lowerLevel) / (upperLevel - lowerLevel), 0.0f, 1.0f) : 0.0f;
    state.interpolationWeight += (target - state.interpolationWeight) * weightAlpha_;
    if (std::abs(target - state.interpolationWeight) < 1.0e-6f)
        state.interpolationWeight = target;
}

void PhaseResponseFir::interpolateSpectrum(int channel) noexcept
{
    const int source = sourceChannel(channel);
    const int detector = masterMode_ ? 0 : channel;
    const auto& state = states_[static_cast<size_t>(detector)];
    auto& output = states_[static_cast<size_t>(channel)].spectrum;
    const auto& lower = spectra_[static_cast<size_t>(source)][static_cast<size_t>(state.lowerLevel)];
    const auto& upper = spectra_[static_cast<size_t>(source)][static_cast<size_t>(state.upperLevel)];
    const float weight = state.interpolationWeight;
    if (state.lowerLevel == state.upperLevel || weight <= 0.0f)
        std::copy(lower.begin(), lower.end(), output.begin());
    else if (weight >= 1.0f)
        std::copy(upper.begin(), upper.end(), output.begin());
    else
    {
        for (size_t i = 0; i < output.size(); ++i)
            output[i] = lower[i] * (1.0f - weight) + upper[i] * weight;
    }
}

void PhaseResponseFir::processFrame(int channel) noexcept
{
    auto& state = states_[static_cast<size_t>(channel)];
    updateLevelWeights(masterMode_ ? 0 : channel);
    interpolateSpectrum(channel);

    std::fill(state.work.begin(), state.work.end(), std::complex<float>(0.0f, 0.0f));
    for (int n = 0; n < kConvolutionBlockSize; ++n)
        state.work[static_cast<size_t>(n)] = std::complex<float>(state.input[static_cast<size_t>(n)], 0.0f);
    fft_.perform(state.work.data(), state.work.data(), false);
    std::copy(state.work.begin(), state.work.end(), state.inputSpectrum.begin());
    std::fill(state.accumulated.begin(), state.accumulated.end(), 0.0f);
    for (int partition = 0; partition < numPartitions_; ++partition)
    {
        const auto* partitionSpectrum = state.spectrum.data() +
            static_cast<std::ptrdiff_t>(partition * (2 * kConvolutionBlockSize));
        for (size_t bin = 0; bin < state.work.size(); ++bin)
            state.work[bin] = state.inputSpectrum[bin] * partitionSpectrum[bin];
        fft_.perform(state.work.data(), state.work.data(), true);
        const int partitionStart = partition * kPartitionSize;
        const int partitionTaps = std::min(kPartitionSize, convolutionLength_ - partitionStart);
        for (int n = 0; n < kConvolutionBlockSize + partitionTaps - 1; ++n)
        {
            const int target = partitionStart + n;
            if (target < static_cast<int>(state.accumulated.size()))
                state.accumulated[static_cast<size_t>(target)] += state.work[static_cast<size_t>(n)].real();
            else if (target < static_cast<int>(state.overlap.size()))
                state.overlap[static_cast<size_t>(target)] += state.work[static_cast<size_t>(n)].real();
        }
    }

    for (int n = 0; n < kConvolutionBlockSize; ++n)
        state.output[static_cast<size_t>(n)] = state.accumulated[static_cast<size_t>(n)] +
                                               state.overlap[static_cast<size_t>(n)];
    const int overlapLength = static_cast<int>(state.overlap.size());
    for (int n = 0; n < overlapLength - kConvolutionBlockSize; ++n)
    {
        const float newTail = n + kConvolutionBlockSize < static_cast<int>(state.accumulated.size())
            ? state.accumulated[static_cast<size_t>(n + kConvolutionBlockSize)] : 0.0f;
        state.overlap[static_cast<size_t>(n)] = state.overlap[static_cast<size_t>(n + kConvolutionBlockSize)] + newTail;
    }
    std::fill(state.overlap.end() - kConvolutionBlockSize, state.overlap.end(), 0.0f);
    state.outputPosition = 0;
    state.outputCount = kConvolutionBlockSize;
}

void PhaseResponseFir::process(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (!loaded_ || channelData == nullptr || numChannels <= 0 || numSamples <= 0)
        return;
    const int activeChannels = std::min({numChannels, numChannels_, kMaxChannels});
    for (int sampleIndex = 0; sampleIndex < numSamples; ++sampleIndex)
    {
        for (int channel = 0; channel < activeChannels; ++channel)
        {
            float* const samples = channelData[channel];
            if (samples == nullptr)
                continue;
            auto& state = states_[static_cast<size_t>(channel)];
            const float input = std::isfinite(samples[sampleIndex]) ? samples[sampleIndex] : 0.0f;
            if (state.outputCount == 0)
            {
                samples[sampleIndex] = 0.0f;
            }
            else
            {
                samples[sampleIndex] = state.output[static_cast<size_t>(state.outputPosition)];
                state.outputPosition++;
                if (state.outputPosition == state.outputCount)
                {
                    state.outputPosition = 0;
                    state.outputCount = 0;
                }
            }

            const int anchor = runtimeAnchors_[static_cast<size_t>(sourceChannel(channel))];
            state.anchorDelay[state.anchorWritePosition] = input;
            const float anchoredInput = state.anchorDelay[
                (state.anchorWritePosition - static_cast<size_t>(anchor)) & state.anchorMask];
            state.anchorWritePosition = (state.anchorWritePosition + 1) & state.anchorMask;
            state.input[static_cast<size_t>(state.inputPosition)] = anchoredInput;
            state.inputPosition++;
            if (!masterMode_ || channel == 0)
            {
                state.envelope = envelopeAlpha_ * state.envelope + (1.0f - envelopeAlpha_) * input * input;
                if (state.envelope < 1.0e-30f)
                    state.envelope = 0.0f;
                const float rms = std::sqrt(state.envelope);
                state.levelVu = rms > 1.0e-6f
                    ? 20.0f * std::log10(rms) - nominal0vuRmsDbfs_ : -120.0f;
            }
            if (state.inputPosition == kConvolutionBlockSize)
            {
                processFrame(channel);
                state.inputPosition = 0;
            }
        }
    }
}

int PhaseResponseFir::getLatencySamples() const noexcept
{
    return std::max(getChannelLatencySamples(0), getChannelLatencySamples(1));
}

int PhaseResponseFir::getChannelLatencySamples(int channel) const noexcept
{
    if (!loaded_)
        return 0;
    return anchors_[static_cast<size_t>(sourceChannel(channel))] + kConvolutionBlockSize;
}

float PhaseResponseFir::getCurrentLevelVu(int channel) const noexcept
{
    return states_[static_cast<size_t>(std::clamp(channel, 0, kMaxChannels - 1))].levelVu;
}

std::vector<float> PhaseResponseFir::getAlignedTaps(int levelIndex, int channel) const
{
    if (!loaded_ || levels_.empty())
        return {};
    const int source = sourceChannel(channel);
    const int index = std::clamp(levelIndex, 0, static_cast<int>(levels_.size()) - 1);
    return alignedTaps_[static_cast<size_t>(source)][static_cast<size_t>(index)];
}

std::complex<double> PhaseResponseFir::evaluateTransferFunction(double frequencyHz, float levelVu, int channel) const
{
    if (!loaded_ || levels_.empty() || alignedTaps_[static_cast<size_t>(sourceChannel(channel))].empty())
        return {1.0, 0.0};
    int lower = 0;
    int upper = static_cast<int>(levels_.size()) - 1;
    float fraction = 0.0f;
    if (levelVu <= levels_.front())
        upper = 0;
    else if (levelVu >= levels_.back())
        lower = upper;
    else
    {
        const auto position = std::upper_bound(levels_.begin(), levels_.end(), levelVu);
        upper = static_cast<int>(position - levels_.begin());
        lower = upper - 1;
        fraction = (levelVu - levels_[static_cast<size_t>(lower)]) /
                   (levels_[static_cast<size_t>(upper)] - levels_[static_cast<size_t>(lower)]);
    }

    const int source = sourceChannel(channel);
    const auto& lowerTaps = alignedTaps_[static_cast<size_t>(source)][static_cast<size_t>(lower)];
    const auto& upperTaps = alignedTaps_[static_cast<size_t>(source)][static_cast<size_t>(upper)];
    std::complex<double> response(0.0, 0.0);
    const double omega = 2.0 * std::numbers::pi * frequencyHz / sampleRate_;
    for (size_t n = 0; n < lowerTaps.size(); ++n)
    {
        const double tap = static_cast<double>(lowerTaps[n]) * (1.0 - static_cast<double>(fraction)) +
                           static_cast<double>(upperTaps[n]) * static_cast<double>(fraction);
        response += tap * std::exp(std::complex<double>(0.0, -omega * static_cast<double>(n)));
    }
    return response;
}

} // namespace tapedb
