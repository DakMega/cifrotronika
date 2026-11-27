#include <tapedb/WowFlutterEngine.hpp>

#include <cmath>
#include <algorithm>
#include <numbers>

namespace tapedb
{

WowFlutterEngine::WowFlutterEngine() noexcept
{
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        delayBuffers_[static_cast<size_t>(ch)].assign(kDelayCapacity, 0.0f);
        writePos_[static_cast<size_t>(ch)] = 0;
    }
    reset();
    // Fixed seed: all tracks of a multitrack transport share the same mechanical
    // modulation (physically coherent wow & flutter across tracks).
    prngState_ = 0x12345678u;
}

void WowFlutterEngine::prepare(double sampleRate, int /*maxBlockSize*/, int /*numChannels*/)
{
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 96000.0;
    baseDelaySamples_ = static_cast<float>(0.0015 * sampleRate_); // 1.5 ms base center delay

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        if (delayBuffers_[static_cast<size_t>(ch)].size() != kDelayCapacity)
        {
            delayBuffers_[static_cast<size_t>(ch)].assign(kDelayCapacity, 0.0f);
        }
        else
        {
            std::fill(delayBuffers_[static_cast<size_t>(ch)].begin(), delayBuffers_[static_cast<size_t>(ch)].end(), 0.0f);
        }
        writePos_[static_cast<size_t>(ch)] = 0;
    }

    reset();
}

void WowFlutterEngine::reset() noexcept
{
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        if (!delayBuffers_[static_cast<size_t>(ch)].empty())
        {
            std::fill(delayBuffers_[static_cast<size_t>(ch)].begin(), delayBuffers_[static_cast<size_t>(ch)].end(), 0.0f);
        }
        writePos_[static_cast<size_t>(ch)] = 0;
    }

    for (int p = 0; p < numOscillators_; ++p)
    {
        oscillators_[static_cast<size_t>(p)].phase = 0.0f;
    }

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        flutterHist_[static_cast<size_t>(ch)].fill(0.0f);
        wowHist_[static_cast<size_t>(ch)].fill(0.0f);
        flutterHistIdx_[static_cast<size_t>(ch)] = 0;
        wowHistIdx_[static_cast<size_t>(ch)] = 0;
    }
    ctrlCounter_.fill(0);
    flutterPrev_.fill(0.0f);
    flutterCur_.fill(0.0f);
    wowPrev_.fill(0.0f);
    wowCur_.fill(0.0f);
    brownianState_.fill(0.0f);
    skewState_ = 0.0f;
    transportTime_ = 0.0;
    resetDriftState();
}

void WowFlutterEngine::resetDriftState() noexcept
{
    driftPhase_ = 0.0;
    spliceRemaining_ = 0;
    spliceSign_ = 0;
    spliceTargetZero_ = false;
    spliceCorrelation_ = 0.0f;
}

float WowFlutterEngine::estimateWrapCorrelation() const noexcept
{
    const int separation = std::max(1, static_cast<int>(std::lround(fixedLatency_ ? fixedDriftBound_ : driftLimit_)));
    double cross = 0.0;
    double energyA = 0.0;
    double energyB = 0.0;
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        const auto& buffer = delayBuffers_[static_cast<size_t>(ch)];
        if (buffer.empty())
            continue;
        const int write = writePos_[static_cast<size_t>(ch)];
        for (int k = 0; k < 128; ++k)
        {
            const int a = (write - k + kDelayCapacity) & kBufferMask;
            const int b = (write - k - separation + kDelayCapacity) & kBufferMask;
            const double x = buffer[static_cast<size_t>(a)];
            const double y = buffer[static_cast<size_t>(b)];
            cross += x * y;
            energyA += x * x;
            energyB += y * y;
        }
    }
    const double denominator = std::sqrt(energyA * energyB);
    if (denominator <= 1.0e-12)
        return 0.0f;
    return static_cast<float>(std::clamp(cross / denominator, -1.0, 1.0));
}

void WowFlutterEngine::designDelayShapeFir(const std::vector<float>& relSpectrumDb,
                                           const std::vector<float>& peakFreqs,
                                           float fLow, float fHigh, float bandRmsPercent, double designSampleRate,
                                           std::array<float, kShapeTaps>& outTaps, float& outScaleSamples) noexcept
{
    outTaps.fill(0.0f);
    outScaleSamples = 0.0f;
    const size_t nBins = relSpectrumDb.size();
    if (nBins < 16 || bandRmsPercent <= 0.0f)
        return;

    // Measured grid: 0.1 .. 200 Hz linear (tape-meas unwarping export)
    const float fMin = 0.1f;
    const float fMax = 200.0f;
    auto binFreq = [&](size_t i) { return fMin + (fMax - fMin) * static_cast<float>(i) / static_cast<float>(nBins - 1); };

    // Relative linear weights in-band, with discrete mechanical lines removed
    // (they are reproduced by the deterministic oscillators, not the noise).
    std::vector<float> w(nBins, 0.0f);
    float wSumSq = 0.0f;
    for (size_t i = 0; i < nBins; ++i)
    {
        const float f = binFreq(i);
        if (f < fLow || f > fHigh)
            continue;
        bool nearPeak = false;
        for (float fp : peakFreqs)
        {
            if (std::abs(f - fp) < 0.5f) { nearPeak = true; break; }
        }
        if (nearPeak)
            continue;
        const float rel = std::pow(10.0f, std::clamp(relSpectrumDb[i], -80.0f, 0.0f) / 20.0f);
        w[i] = rel;
        wSumSq += rel * rel;
    }
    if (wSumSq <= 1.0e-12f)
        return;

    // Per-line speed amplitude (%) and physical delay amplitude (seconds):
    // A_i = bandRMS * w_i / sqrt(sum w^2);  D_i = (A_i/100) / (2*pi*f_i)
    const float norm = bandRmsPercent / std::sqrt(wSumSq);
    constexpr float kTwoPi = 6.283185307179586476925f;
    std::vector<float> delayAmpSec(nBins, 0.0f);
    double delayRmsSq = 0.0;
    for (size_t i = 0; i < nBins; ++i)
    {
        if (w[i] <= 0.0f)
            continue;
        const float f = binFreq(i);
        const float d = (norm * w[i] * 0.01f) / (kTwoPi * f);
        delayAmpSec[i] = d;
        delayRmsSq += 0.5 * static_cast<double>(d) * d;
    }
    const float delayRmsSamples = static_cast<float>(std::sqrt(delayRmsSq) * sampleRate_);
    // FIR runs at the control rate; scale stays in audio-rate delay samples
    if (!(delayRmsSamples > 1.0e-4f))
        return;

    // Frequency-sampling FIR design on the host grid: interpolate D(f),
    // zero above 220 Hz with a cosine roll-off, zero-phase IDFT, center, Hann.
    constexpr int N = kShapeTaps;
    constexpr int Nhalf = N / 2;
    std::array<float, Nhalf + 1> mag{};
    const float binHz = static_cast<float>(designSampleRate) / static_cast<float>(N);
    for (int k = 0; k <= Nhalf; ++k)
    {
        const float f = static_cast<float>(k) * binHz;
        float d = 0.0f;
        if (f >= fMin && f <= fMax)
        {
            const float pos = (f - fMin) / (fMax - fMin) * static_cast<float>(nBins - 1);
            const size_t i0 = static_cast<size_t>(pos);
            const size_t i1 = std::min(nBins - 1, i0 + 1);
            const float frac = pos - static_cast<float>(i0);
            d = (1.0f - frac) * delayAmpSec[i0] + frac * delayAmpSec[i1];
        }
        if (f > 200.0f)
        {
            const float u = std::clamp((f - 200.0f) / 50.0f, 0.0f, 1.0f);
            d *= 0.5f * (1.0f + std::cos(3.14159265f * u));
        }
        mag[static_cast<size_t>(k)] = d;
    }

    std::array<float, N> ir{};
    for (int n = 0; n < N; ++n)
    {
        double sum = static_cast<double>(mag[0]);
        const double phaseStep = (kTwoPi * static_cast<double>(n)) / static_cast<double>(N);
        for (int k = 1; k < Nhalf; ++k)
            sum += 2.0 * static_cast<double>(mag[static_cast<size_t>(k)]) * std::cos(static_cast<double>(k) * phaseStep);
        sum += static_cast<double>(mag[Nhalf]) * std::cos(static_cast<double>(Nhalf) * phaseStep);
        ir[static_cast<size_t>(n)] = static_cast<float>(sum / static_cast<double>(N));
    }

    double energy = 0.0;
    for (int n = 0; n < N; ++n)
    {
        const int symIdx = (n - Nhalf + N) & kShapeMask;
        const float hann = 0.5f * (1.0f - std::cos((kTwoPi * static_cast<float>(n)) / static_cast<float>(N - 1)));
        const float tap = ir[static_cast<size_t>(symIdx)] * hann;
        outTaps[static_cast<size_t>(n)] = tap;
        energy += static_cast<double>(tap) * tap;
    }
    if (energy <= 1.0e-24)
        return;
    const float inv = static_cast<float>(1.0 / std::sqrt(energy));
    for (int n = 0; n < N; ++n)
        outTaps[static_cast<size_t>(n)] *= inv;

    outScaleSamples = delayRmsSamples;
}

void WowFlutterEngine::configure(const WowFlutterSpec& spec, double sampleRate) noexcept
{
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 96000.0;
    baseDelaySamples_ = static_cast<float>(0.0015 * sampleRate_); // 1.5 ms base center delay

    float totalL = spec.totalWfRmsPercentL;
    float totalR = spec.totalWfRmsPercentR;
    float wowL = spec.wowRmsPercentL;
    float wowR = spec.wowRmsPercentR;
    float flutterL = spec.flutterRmsPercentL;
    float flutterR = spec.flutterRmsPercentR;
    if (!spec.measurementValidL && spec.measurementValidR)
    {
        totalL = totalR;
        wowL = wowR;
        flutterL = flutterR;
    }
    if (!spec.measurementValidR && spec.measurementValidL)
    {
        totalR = totalL;
        wowR = wowL;
        flutterR = flutterL;
    }

    totalWfRmsPercent_ = std::max(0.01f, (totalL + totalR) * 0.5f);
    const float wowRmsPercent = std::max(0.0f, (wowL + wowR) * 0.5f);
    const float flutterRmsPercent = std::max(0.0f, (flutterL + flutterR) * 0.5f);
    azimuthSkewRmsUs_ = spec.azimuthSkewRmsUs;
    speedRatio_ = (spec.speedRatio > 0.5 && spec.speedRatio < 1.5) ? spec.speedRatio : 1.0;

    hasMeasuredTrajectory_ = false;
    trajectoryDuration_ = 0.0;
    trajectorySampleRate_ = spec.trajectorySampleRate;
    for (auto& trajectory : delayTrajectory_) trajectory.clear();
    float measuredSwing = 0.0f;
    if (trajectorySampleRate_ > 0.0f)
    {
        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            const auto& source = ch % 2 == 0 ? spec.speedTrajectoryL : spec.speedTrajectoryR;
            if (source.size() < 16) continue;
            auto& delay = delayTrajectory_[static_cast<size_t>(ch)];
            delay.resize(source.size());
            double integrated = 0.0;
            delay[0] = 0.0f;
            for (size_t i = 1; i < source.size(); ++i)
            {
                integrated += 0.5 * (static_cast<double>(source[i - 1]) + source[i]) * 0.01 * sampleRate_ / trajectorySampleRate_;
                delay[i] = static_cast<float>(integrated);
            }
            trajectoryDuration_ = std::max(trajectoryDuration_, static_cast<double>(source.size() - 1) / trajectorySampleRate_);
            for (float value : delay)
                measuredSwing = std::max(measuredSwing, std::abs(value));
            hasMeasuredTrajectory_ = true;
        }
    }

    // Convert azimuth skew RMS to delay samples: skew_samples = skew_us * 10^-6 * fs
    skewAmplitudeSamples_ = static_cast<float>(azimuthSkewRmsUs_ * 1.0e-6 * sampleRate_ * 1.41421356); // peak ~ sqrt(2)*RMS

    // 1. Configure discrete mechanical wow & flutter sinusoidal peaks
    constexpr float kTwoPi = 6.283185307179586476925f;
    numOscillators_ = 0;
    std::array<float, kMaxDiscretePeaks> peakWeights{};
    std::vector<float> peakFreqs;

    const auto& peaks = spec.discretePeaks;
    const int count = std::min(static_cast<int>(peaks.size()), kMaxDiscretePeaks);

    for (int i = 0; i < count; ++i)
    {
        const auto& peak = peaks[static_cast<size_t>(i)];
        if (peak.frequencyHz > 0.05f && peak.frequencyHz < 50.0f)
        {
            peakFreqs.push_back(peak.frequencyHz);
            auto& osc = oscillators_[static_cast<size_t>(numOscillators_)];
            osc.frequencyHz = peak.frequencyHz;
            osc.phaseStep = (kTwoPi * osc.frequencyHz) / static_cast<float>(sampleRate_);
            osc.phase = 0.0f;
            osc.cosPh = 1.0f;
            osc.sinPh = 0.0f;
            osc.cosStep = std::cos(osc.phaseStep);
            osc.sinStep = std::sin(osc.phaseStep);

            // Relative weight of this mechanical line within the wow band
            const float peakRelLinear = std::pow(10.0f, std::clamp(peak.amplitudeDb, -40.0f, 0.0f) / 20.0f);
            peakWeights[static_cast<size_t>(numOscillators_)] = peakRelLinear;
            osc.active = true;
            numOscillators_++;
        }
    }

    // Fallback default mechanical oscillators if preset has no discrete peaks
    if (numOscillators_ == 0)
    {
        // Capstan 4.76 Hz
        oscillators_[0].frequencyHz = 4.76f;
        oscillators_[0].phaseStep = (kTwoPi * 4.76f) / static_cast<float>(sampleRate_);
        oscillators_[0].cosStep = std::cos(oscillators_[0].phaseStep);
        oscillators_[0].sinStep = std::sin(oscillators_[0].phaseStep);
        oscillators_[0].cosPh = 1.0f; oscillators_[0].sinPh = 0.0f;
        oscillators_[0].delayAmplitudeSamples = std::clamp(0.0005f / (kTwoPi * 4.76f) * static_cast<float>(sampleRate_), 0.1f, 1024.0f);
        oscillators_[0].phase = 0.0f;
        oscillators_[0].active = true;

        // Reel wobble 1.22 Hz
        oscillators_[1].frequencyHz = 1.22f;
        oscillators_[1].phaseStep = (kTwoPi * 1.22f) / static_cast<float>(sampleRate_);
        oscillators_[1].cosStep = std::cos(oscillators_[1].phaseStep);
        oscillators_[1].sinStep = std::sin(oscillators_[1].phaseStep);
        oscillators_[1].cosPh = 1.0f; oscillators_[1].sinPh = 0.0f;
        oscillators_[1].delayAmplitudeSamples = std::clamp(0.0003f / (kTwoPi * 1.22f) * static_cast<float>(sampleRate_), 0.1f, 1024.0f);
        oscillators_[1].phase = 0.0f;
        oscillators_[1].active = true;

        numOscillators_ = 2;
    }

    // Discrete mechanical lines carry their measured share of their own band
    // (wow < 6 Hz, flutter >= 6 Hz): normalize sinusoid amplitudes so the line
    // group contributes 60% of the band RMS; shaped noise carries the rest.
    {
        const float wowBand = (wowRmsPercent > 0.001f) ? wowRmsPercent : totalWfRmsPercent_ * 0.6f;
        const float flutBand = (flutterRmsPercent > 0.001f) ? flutterRmsPercent : totalWfRmsPercent_ * 0.4f;
        float wSumWow = 0.0f, wSumFlut = 0.0f;
        for (int i = 0; i < numOscillators_; ++i)
        {
            const float w2 = peakWeights[static_cast<size_t>(i)] * peakWeights[static_cast<size_t>(i)];
            if (oscillators_[static_cast<size_t>(i)].frequencyHz < 6.0f)
                wSumWow += w2;
            else
                wSumFlut += w2;
        }
        for (int i = 0; i < numOscillators_; ++i)
        {
            auto& osc = oscillators_[static_cast<size_t>(i)];
            const bool isWow = (osc.frequencyHz < 6.0f);
            const float wSum = isWow ? wSumWow : wSumFlut;
            if (wSum <= 1.0e-12f)
                continue;
            const float band = isWow ? wowBand : flutBand;
            const float targetRmsFrac = 0.6f * band * 0.01f;
            const float speedAmpFrac = 1.41421356f * targetRmsFrac * peakWeights[static_cast<size_t>(i)] / std::sqrt(wSum);
            const float delayAmpSec = speedAmpFrac / (kTwoPi * osc.frequencyHz);
            osc.delayAmplitudeSamples = std::clamp(delayAmpSec * static_cast<float>(sampleRate_), 0.01f, 1024.0f);
        }
    }

    ctrlDecim_ = std::max(1, static_cast<int>(std::lround(sampleRate_ / 4000.0)));
    const double ctrlRate = sampleRate_ / static_cast<double>(ctrlDecim_);
    constexpr float kFlutterCutoffHz = 35.0f;
    brownianAlpha_ = std::exp(-kTwoPi * kFlutterCutoffHz / static_cast<float>(sampleRate_));
    float modSwing = 0.0f;
    for (int p = 0; p < numOscillators_; ++p)
        modSwing += oscillators_[static_cast<size_t>(p)].delayAmplitudeSamples;

    const float totals[kMaxChannels] = {totalL, totalR, totalL, totalR, totalL, totalR, totalL, totalR};
    const float wows[kMaxChannels] = {wowL, wowR, wowL, wowR, wowL, wowR, wowL, wowR};
    const float flutters[kMaxChannels] = {flutterL, flutterR, flutterL, flutterR, flutterL, flutterR, flutterL, flutterR};
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        const size_t idx = static_cast<size_t>(ch);
        const bool right = (ch % 2 == 1);
        const bool sourceValid = right ? spec.measurementValidR : spec.measurementValidL;
        const bool otherValid = right ? spec.measurementValidL : spec.measurementValidR;
        const auto& sharedPsd = spec.wowFlutterPsd;
        const auto& channelPsd = right ? spec.wowFlutterPsdR : spec.wowFlutterPsdL;
        const auto& otherPsd = right ? spec.wowFlutterPsdL : spec.wowFlutterPsdR;
        const auto& psd = !sourceValid && otherValid ? otherPsd : (channelPsd.empty() ? sharedPsd : channelPsd);
        const float channelFlutter = std::max(0.0f, flutters[ch]);
        const float channelWow = std::max(0.0f, wows[ch]);
        oscillatorGain_[idx] = totals[ch] / std::max(0.01f, totalWfRmsPercent_);

        flutterScaleSamples_[idx] = 0.0f;
        wowScaleSamples_[idx] = 0.0f;
        hasMeasuredSpectrum_[idx] = false;
        if (!psd.empty() && channelFlutter > 0.001f)
        {
            const float flutterResidual = std::sqrt(std::max(0.0f, channelFlutter * channelFlutter * (1.0f - 0.36f)));
            designDelayShapeFir(psd, peakFreqs, 6.0f, 200.0f, flutterResidual, ctrlRate,
                                flutterShapeTaps_[idx], flutterScaleSamples_[idx]);
            const float wowResidual = std::sqrt(std::max(0.0f, channelWow * channelWow * (1.0f - 0.36f)));
            if (wowResidual > 0.001f)
                designDelayShapeFir(psd, peakFreqs, 0.1f, 6.0f, wowResidual, ctrlRate,
                                    wowShapeTaps_[idx], wowScaleSamples_[idx]);
            hasMeasuredSpectrum_[idx] = flutterScaleSamples_[idx] > 0.0f;
        }

        const float flutterFrac = ((channelFlutter > 0.001f) ? channelFlutter : totals[ch] * 0.4f) * 0.01f;
        brownianAmplitudeSamples_[idx] = std::clamp((flutterFrac / (kTwoPi * kFlutterCutoffHz)) * static_cast<float>(sampleRate_) * 2.0f, 0.05f, 10.0f);
        modSwing = std::max(modSwing, 4.0f * (flutterScaleSamples_[idx] + wowScaleSamples_[idx] + brownianAmplitudeSamples_[idx]));
    }

    modSwing = std::max(modSwing, measuredSwing);
    modSwing += skewAmplitudeSamples_ + 16.0f;
    fixedDriftBound_ = std::clamp(0.020 * sampleRate_, 64.0, 1024.0);
    spliceLength_ = std::max(64, static_cast<int>(std::lround(0.040 * sampleRate_)));
    baseDelaySamples_ = std::max(static_cast<float>(0.0015 * sampleRate_), modSwing + static_cast<float>(fixedDriftBound_) + 32.0f);

    // 3. Configure dynamic azimuth skew tape weave 1-pole filter (fc ~ 2.5 Hz mechanical tape weave)
    constexpr float kSkewCutoffHz = 2.5f;
    skewAlpha_ = std::exp(-kTwoPi * kSkewCutoffHz / static_cast<float>(sampleRate_));
    skewGain_ = std::sqrt((1.0f + skewAlpha_) / std::max(1.0e-6f, 1.0f - skewAlpha_));

    isConfigured_ = true;
    reset();
}

void WowFlutterEngine::configure(const TapeDbPackage& package, double sampleRate) noexcept
{
    configure(package.getWowFlutter(), sampleRate);
    if (!package.getWowFlutter().captureValid)
        setBypass(true);
}

float WowFlutterEngine::modulationSample(int channel, bool advanceOscillators) noexcept
{
    const size_t idx = static_cast<size_t>(masterMode_ ? 0 : channel);
    float wowMod = 0.0f;
    for (int p = 0; p < numOscillators_; ++p)
    {
        auto& osc = oscillators_[static_cast<size_t>(p)];
        if (osc.active)
        {
            wowMod += osc.delayAmplitudeSamples * osc.cosPh;
            if (!advanceOscillators)
                continue;
            const float nc = osc.cosPh * osc.cosStep - osc.sinPh * osc.sinStep;
            const float ns = osc.sinPh * osc.cosStep + osc.cosPh * osc.sinStep;
            osc.cosPh = nc;
            osc.sinPh = ns;
            osc.phase += osc.phaseStep;
            if (osc.phase >= 6.283185307179586476925f)
                osc.phase -= 6.283185307179586476925f;
        }
    }
    if (advanceOscillators && ++rotNormCounter_ >= 256)
    {
        rotNormCounter_ = 0;
        for (int p = 0; p < numOscillators_; ++p)
        {
            auto& osc = oscillators_[static_cast<size_t>(p)];
            const float mag = std::sqrt(osc.cosPh * osc.cosPh + osc.sinPh * osc.sinPh);
            if (mag > 1.0e-6f)
            {
                osc.cosPh /= mag;
                osc.sinPh /= mag;
            }
        }
    }

    float flutterMod = 0.0f;
    float wowNoiseMod = 0.0f;
    if (hasMeasuredSpectrum_[idx])
    {
        if (++ctrlCounter_[idx] >= ctrlDecim_)
        {
            ctrlCounter_[idx] = 0;
            flutterPrev_[idx] = flutterCur_[idx];
            wowPrev_[idx] = wowCur_[idx];

            flutterHist_[idx][static_cast<size_t>(flutterHistIdx_[idx])] = nextRandomUniform();
            float accF = 0.0f;
            for (int t = 0; t < kShapeTaps; ++t)
            {
                const int rIdx = (flutterHistIdx_[idx] - t + kShapeTaps) & kShapeMask;
                accF += flutterShapeTaps_[idx][static_cast<size_t>(t)] * flutterHist_[idx][static_cast<size_t>(rIdx)];
            }
            flutterHistIdx_[idx] = (flutterHistIdx_[idx] + 1) & kShapeMask;
            flutterCur_[idx] = flutterScaleSamples_[idx] * accF;

            wowHist_[idx][static_cast<size_t>(wowHistIdx_[idx])] = nextRandomUniform();
            float accW = 0.0f;
            for (int t = 0; t < kShapeTaps; ++t)
            {
                const int rIdx = (wowHistIdx_[idx] - t + kShapeTaps) & kShapeMask;
                accW += wowShapeTaps_[idx][static_cast<size_t>(t)] * wowHist_[idx][static_cast<size_t>(rIdx)];
            }
            wowHistIdx_[idx] = (wowHistIdx_[idx] + 1) & kShapeMask;
            wowCur_[idx] = wowScaleSamples_[idx] * accW;
        }
        const float u = static_cast<float>(ctrlCounter_[idx]) / static_cast<float>(ctrlDecim_);
        flutterMod = (1.0f - u) * flutterPrev_[idx] + u * flutterCur_[idx];
        wowNoiseMod = (1.0f - u) * wowPrev_[idx] + u * wowCur_[idx];
    }
    else
    {
        const float white = nextRandomUniform();
        brownianState_[idx] = brownianAlpha_ * brownianState_[idx] + (1.0f - brownianAlpha_) * white;
        brownianState_[idx] = flushDenormal(brownianState_[idx]);
        flutterMod = brownianState_[idx] * brownianAmplitudeSamples_[idx];
    }

    return wowMod * oscillatorGain_[idx] + flutterMod + wowNoiseMod;
}

float WowFlutterEngine::measuredDelaySample(int channel, double timeSeconds) const noexcept
{
    if (!hasMeasuredTrajectory_ || trajectoryDuration_ <= 0.0)
        return 0.0f;
    const int sourceChannel = masterMode_ ? 0 : channel;
    const auto& trajectory = delayTrajectory_[static_cast<size_t>(sourceChannel)];
    if (trajectory.empty())
    {
        const auto& fallback = delayTrajectory_[static_cast<size_t>(sourceChannel == 0 ? 1 : 0)];
        if (fallback.empty()) return 0.0f;
        return measuredDelaySample(sourceChannel == 0 ? 1 : 0, timeSeconds);
    }
    double t = std::fmod(std::max(0.0, timeSeconds), trajectoryDuration_);
    const double position = t * trajectorySampleRate_;
    const size_t i0 = std::min(static_cast<size_t>(position), trajectory.size() - 1);
    const size_t i1 = (i0 + 1) % trajectory.size();
    const float fraction = static_cast<float>(position - std::floor(position));
    float value = (1.0f - fraction) * trajectory[i0] + fraction * trajectory[i1];
    const double crossfade = 0.500;
    if (t > trajectoryDuration_ - crossfade)
    {
        const double u = (t - (trajectoryDuration_ - crossfade)) / crossfade;
        const float w = static_cast<float>(0.5 - 0.5 * std::cos(std::numbers::pi * std::clamp(u, 0.0, 1.0)));
        value = (1.0f - w) * value + w * trajectory.front();
    }
    return value;
}

void WowFlutterEngine::process(float* left, float* right, int numSamples) noexcept
{
    if (numSamples <= 0 || bypass_ || !isConfigured_ || (depth_ <= 0.0001f && !fixedLatency_))
    {
        return;
    }

    // Multitrack transport coherent phase lock to host DAW clock
    if (syncEnabled_ && hostTimeSeconds_ >= 0.0)
    {
        for (int p = 0; p < numOscillators_; ++p)
        {
            auto& osc = oscillators_[static_cast<size_t>(p)];
            if (osc.active)
            {
                const double cycles = static_cast<double>(osc.frequencyHz) * hostTimeSeconds_;
                const double fracCycles = cycles - std::floor(cycles);
                osc.phase = static_cast<float>(fracCycles * 6.283185307179586476925);
                osc.cosPh = static_cast<float>(std::cos(osc.phase));
                osc.sinPh = static_cast<float>(std::sin(osc.phase));
            }
        }
    }

    const bool wfActive = (depth_ > 0.0001f);
    const double driftRate = wfActive ? (1.0 - speedRatio_) : 0.0;
    auto clampDelay = [&](float rawDelay) noexcept {
        return std::isfinite(rawDelay)
            ? std::clamp(rawDelay, 4.0f, static_cast<float>(kDelayCapacity - 8))
            : baseDelaySamples_;
    };

    const bool transportLocked = syncEnabled_ && hostTimeSeconds_ >= 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        const double timeSeconds = transportLocked ? hostTimeSeconds_ + static_cast<double>(i) / sampleRate_ : transportTime_;
        float totalModL = 0.0f;
        float totalModR = 0.0f;
        if (wfActive)
        {
            if (hasMeasuredTrajectory_)
            {
                totalModL = measuredDelaySample(0, timeSeconds) * depth_;
                totalModR = right != nullptr ? measuredDelaySample(1, timeSeconds) * depth_ : totalModL;
            }
            else
            {
                totalModL = modulationSample(0, true) * depth_;
                totalModR = right != nullptr ? modulationSample(1, false) * depth_ : totalModL;
            }
        }
        transportTime_ += 1.0 / sampleRate_;

        // Dynamic azimuth skew tape weave (bandlimited 2.5 Hz mechanical weave)
        const float whiteSkew = wfActive ? nextRandomUniform() : 0.0f;
        skewState_ = skewAlpha_ * skewState_ + (1.0f - skewAlpha_) * whiteSkew;
        skewState_ = flushDenormal(skewState_);
        const float skewMod = (masterMode_ || !wfActive) ? 0.0f : (skewState_ * skewGain_) * skewAmplitudeSamples_ * depth_;

        if (fixedLatency_)
        {
            if (!wfActive)
            {
                // When W&F turns off in fixed-latency mode, smoothly crossfade any
                // accumulated net speed drift back to 0.0 so Dry/Wet < 100% never keeps
                // a static comb filter offset.
                if (spliceRemaining_ <= 0 && std::abs(driftPhase_) > 1.0e-4)
                {
                    spliceRemaining_ = spliceLength_;
                    spliceSign_ = 0;
                    spliceTargetZero_ = true;
                    spliceCorrelation_ = (std::abs(driftPhase_) < 8.0) ? 1.0f : 0.0f;
                }
            }
            else
            {
                if (std::abs(driftRate) > 1.0e-12)
                {
                    const int sign = driftRate > 0.0 ? 1 : -1;
                    const double distance = sign > 0 ? fixedDriftBound_ - driftPhase_ : driftPhase_ + fixedDriftBound_;
                    if (spliceRemaining_ <= 0 && distance <= static_cast<double>(spliceLength_) * std::abs(driftRate))
                    {
                        spliceRemaining_ = spliceLength_;
                        spliceSign_ = sign;
                        spliceTargetZero_ = false;
                        spliceCorrelation_ = estimateWrapCorrelation();
                    }
                }
                driftPhase_ += driftRate;
            }
        }
        else
        {
            driftPhase_ += driftRate;
            if (spliceRemaining_ <= 0 && std::abs(driftPhase_) > driftLimit_ - static_cast<double>(spliceLength_) * std::abs(driftRate))
            {
                spliceRemaining_ = spliceLength_;
                spliceSign_ = driftPhase_ > 0.0 ? 1 : -1;
                spliceTargetZero_ = false;
                spliceCorrelation_ = estimateWrapCorrelation();
            }
        }

        const bool splicing = spliceRemaining_ > 0;
        const float u = splicing ? 1.0f - static_cast<float>(spliceRemaining_) / static_cast<float>(spliceLength_) : 0.0f;
        const float fade = 0.5f - 0.5f * std::cos(3.14159265358979f * u);
        const float mixNorm = 1.0f / std::sqrt(std::max(0.5f, 1.0f + 2.0f * spliceCorrelation_ * fade * (1.0f - fade)));
        const double wrap = fixedLatency_ ? fixedDriftBound_ : driftLimit_;
        const double phaseB = spliceTargetZero_ ? 0.0 : (driftPhase_ - static_cast<double>(spliceSign_) * wrap);

        const float delayL = clampDelay(baseDelaySamples_ + totalModL + 0.5f * skewMod + static_cast<float>(driftPhase_));
        const float delayR = clampDelay(baseDelaySamples_ + totalModR - 0.5f * skewMod + static_cast<float>(driftPhase_));
        const float delayLB = clampDelay(baseDelaySamples_ + totalModL + 0.5f * skewMod + static_cast<float>(phaseB));
        const float delayRB = clampDelay(baseDelaySamples_ + totalModR - 0.5f * skewMod + static_cast<float>(phaseB));

        if (left != nullptr)
        {
            auto& bufL = delayBuffers_[0];
            int& wL = writePos_[0];
            bufL[static_cast<size_t>(wL)] = std::isfinite(left[i]) ? left[i] : 0.0f;
            float out = readHermite(bufL.data(), wL, delayL);
            if (splicing)
            {
                const float outB = readHermite(bufL.data(), wL, delayLB);
                out = mixNorm * ((1.0f - fade) * out + fade * outB);
            }
            left[i] = flushDenormal(out);
            wL = (wL + 1) & kBufferMask;
        }

        if (right != nullptr)
        {
            auto& bufR = delayBuffers_[1];
            int& wR = writePos_[1];
            bufR[static_cast<size_t>(wR)] = std::isfinite(right[i]) ? right[i] : 0.0f;
            float out = readHermite(bufR.data(), wR, delayR);
            if (splicing)
            {
                const float outB = readHermite(bufR.data(), wR, delayRB);
                out = mixNorm * ((1.0f - fade) * out + fade * outB);
            }
            right[i] = flushDenormal(out);
            wR = (wR + 1) & kBufferMask;
        }

        if (splicing && --spliceRemaining_ <= 0)
        {
            driftPhase_ = phaseB;
            spliceSign_ = 0;
            spliceTargetZero_ = false;
        }
    }
}

void WowFlutterEngine::processChannel(int channel, float* channelData, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || bypass_ || !isConfigured_ || (depth_ <= 0.0001f && !fixedLatency_))
    {
        return;
    }

    const size_t ch = static_cast<size_t>(std::clamp(channel, 0, kMaxChannels - 1));
    auto& buf = delayBuffers_[ch];
    int& w = writePos_[ch];

    if (syncEnabled_ && hostTimeSeconds_ >= 0.0)
    {
        for (int p = 0; p < numOscillators_; ++p)
        {
            auto& osc = oscillators_[static_cast<size_t>(p)];
            if (osc.active)
            {
                const double cycles = static_cast<double>(osc.frequencyHz) * hostTimeSeconds_;
                const double fracCycles = cycles - std::floor(cycles);
                osc.phase = static_cast<float>(fracCycles * 6.283185307179586476925);
                osc.cosPh = static_cast<float>(std::cos(osc.phase));
                osc.sinPh = static_cast<float>(std::sin(osc.phase));
            }
        }
    }

    const bool wfActive = (depth_ > 0.0001f);
    const double driftRate = wfActive ? (1.0 - speedRatio_) : 0.0;
    auto clampDelay = [&](float rawDelay) noexcept {
        return std::isfinite(rawDelay)
            ? std::clamp(rawDelay, 4.0f, static_cast<float>(kDelayCapacity - 8))
            : baseDelaySamples_;
    };

    const bool transportLocked = syncEnabled_ && hostTimeSeconds_ >= 0.0;
    for (int i = 0; i < numSamples; ++i)
    {
        const double timeSeconds = transportLocked ? hostTimeSeconds_ + static_cast<double>(i) / sampleRate_ : transportTime_;
        const float totalMod = wfActive
            ? (hasMeasuredTrajectory_ ? measuredDelaySample(static_cast<int>(ch), timeSeconds)
                                      : modulationSample(static_cast<int>(ch), channel == 0)) * depth_
            : 0.0f;
        transportTime_ += 1.0 / sampleRate_;

        if (fixedLatency_)
        {
            if (!wfActive)
            {
                if (spliceRemaining_ <= 0 && std::abs(driftPhase_) > 1.0e-4)
                {
                    spliceRemaining_ = spliceLength_;
                    spliceSign_ = 0;
                    spliceTargetZero_ = true;
                    spliceCorrelation_ = (std::abs(driftPhase_) < 8.0) ? 1.0f : 0.0f;
                }
            }
            else
            {
                if (std::abs(driftRate) > 1.0e-12)
                {
                    const int sign = driftRate > 0.0 ? 1 : -1;
                    const double distance = sign > 0 ? fixedDriftBound_ - driftPhase_ : driftPhase_ + fixedDriftBound_;
                    if (spliceRemaining_ <= 0 && distance <= static_cast<double>(spliceLength_) * std::abs(driftRate))
                    {
                        spliceRemaining_ = spliceLength_;
                        spliceSign_ = sign;
                        spliceTargetZero_ = false;
                        spliceCorrelation_ = estimateWrapCorrelation();
                    }
                }
                driftPhase_ += driftRate;
            }
        }
        else
        {
            driftPhase_ += driftRate;
            if (spliceRemaining_ <= 0 && std::abs(driftPhase_) > driftLimit_ - static_cast<double>(spliceLength_) * std::abs(driftRate))
            {
                spliceRemaining_ = spliceLength_;
                spliceSign_ = driftPhase_ > 0.0 ? 1 : -1;
                spliceTargetZero_ = false;
                spliceCorrelation_ = estimateWrapCorrelation();
            }
        }

        const bool splicing = spliceRemaining_ > 0;
        const float u = splicing ? 1.0f - static_cast<float>(spliceRemaining_) / static_cast<float>(spliceLength_) : 0.0f;
        const float fade = 0.5f - 0.5f * std::cos(3.14159265358979f * u);
        const float mixNorm = 1.0f / std::sqrt(std::max(0.5f, 1.0f + 2.0f * spliceCorrelation_ * fade * (1.0f - fade)));
        const double wrap = fixedLatency_ ? fixedDriftBound_ : driftLimit_;
        const double phaseB = spliceTargetZero_ ? 0.0 : (driftPhase_ - static_cast<double>(spliceSign_) * wrap);
        const float delay = clampDelay(baseDelaySamples_ + totalMod + static_cast<float>(driftPhase_));
        const float delayB = clampDelay(baseDelaySamples_ + totalMod + static_cast<float>(phaseB));

        buf[static_cast<size_t>(w)] = std::isfinite(channelData[i]) ? channelData[i] : 0.0f;
        float out = readHermite(buf.data(), w, delay);
        if (splicing)
        {
            const float outB = readHermite(buf.data(), w, delayB);
            out = mixNorm * ((1.0f - fade) * out + fade * outB);
        }
        channelData[i] = flushDenormal(out);
        w = (w + 1) & kBufferMask;

        if (splicing && --spliceRemaining_ <= 0)
        {
            driftPhase_ = phaseB;
            spliceSign_ = 0;
            spliceTargetZero_ = false;
        }
    }
}

void WowFlutterEngine::process(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || bypass_ || !isConfigured_ || (depth_ <= 0.0001f && !fixedLatency_))
    {
        return;
    }

    if (numChannels == 2 && channelData[0] != nullptr && channelData[1] != nullptr)
    {
        process(channelData[0], channelData[1], numSamples);
        return;
    }

    const int channelsToProcess = std::min(numChannels, kMaxChannels);
    for (int ch = 0; ch < channelsToProcess; ++ch)
    {
        if (channelData[ch] != nullptr)
        {
            processChannel(ch, channelData[ch], numSamples);
        }
    }
}

} // namespace tapedb
