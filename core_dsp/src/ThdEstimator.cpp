#include <tapedb/ThdEstimator.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

namespace tapedb
{

ThdEstimator::ThdEstimator() noexcept
{
    for (int n = 0; n < kCohFftSize; ++n)
        cohWindow_[static_cast<size_t>(n)] = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * n / kCohFftSize));
    prepare(48000.0);
}

void ThdEstimator::prepare(double sampleRate) noexcept
{
    sampleRate_ = sampleRate > 0.0 ? sampleRate : 48000.0;
    const double dtHop = static_cast<double>(kCohHopSize) / sampleRate_;
    alphaSpec_ = std::exp(-dtHop / 0.045);
    reset();
}

void ThdEstimator::reset() noexcept
{
    stateL_ = ChannelState{};
    stateR_ = ChannelState{};
    cohCleanFft_.fill(0.0f);
    cohSatFft_.fill(0.0f);
    fftBuffer_.fill(0.0f);
    windowBuffer_.fill(0.0f);
}

void ThdEstimator::resetProjection() noexcept
{
    auto resetSpec = [](ChannelState& st) {
        st.cleanRing.fill(0.0f);
        st.satRing.fill(0.0f);
        for (int m = 0; m < kCohFrames; ++m)
        {
            const size_t fm = static_cast<size_t>(m);
            st.histPxx[fm].fill(0.0);
            st.histPyy[fm].fill(0.0);
            st.histPxyRe[fm].fill(0.0);
            st.histPxyIm[fm].fill(0.0);
        }
        st.histPos = 0;
        st.ringPos = 0;
        st.hopCounter = 0;
        st.filledSamples = 0;
    };
    resetSpec(stateL_);
    resetSpec(stateR_);
}

float ThdEstimator::estimateFundamental(const float* signal, int numSamples) const noexcept
{
    if (signal == nullptr || numSamples < 64 || sampleRate_ <= 0.0)
        return 0.0f;

    constexpr int fftSize = 1024;
    const int analysisSamples = std::min(numSamples, fftSize);
    fftBuffer_.fill(0.0f);
    double energy = 0.0;
    for (int n = 0; n < analysisSamples; ++n)
    {
        const float window = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * n / analysisSamples));
        windowBuffer_[static_cast<size_t>(n)] = window;
        const float sample = signal[n] * window;
        fftBuffer_[static_cast<size_t>(n)] = sample;
        energy += static_cast<double>(sample) * sample;
    }
    if (std::sqrt(energy / static_cast<double>(analysisSamples)) < kSquelchThreshold)
        return 0.0f;

    fft_.performRealOnlyForwardTransform(fftBuffer_.data(), true);
    const float binHz = static_cast<float>(sampleRate_) / static_cast<float>(fftSize);
    const int low = std::max(1, static_cast<int>(std::ceil(50.0f / binHz)));
    const int high = std::min(fftSize / 2 - 1, static_cast<int>(std::floor(5000.0f / binHz)));
    const auto* spectrum = reinterpret_cast<const std::complex<float>*>(fftBuffer_.data());
    int bestBin = low;
    float bestDb = -180.0f;
    for (int bin = low; bin <= high; ++bin)
    {
        const auto value = spectrum[bin];
        const float db = 20.0f * std::log10(std::max(std::abs(value), 1.0e-12f));
        if (db > bestDb)
        {
            bestDb = db;
            bestBin = bin;
        }
    }
    if (bestBin <= low || bestBin >= high)
        return static_cast<float>(bestBin) * binHz;

    const auto left = spectrum[bestBin - 1];
    const auto right = spectrum[bestBin + 1];
    const float dbL = 20.0f * std::log10(std::max(std::abs(left), 1.0e-12f));
    const float dbR = 20.0f * std::log10(std::max(std::abs(right), 1.0e-12f));
    const float denominator = dbL - 2.0f * bestDb + dbR;
    const float offset = std::abs(denominator) > 1.0e-6f
        ? std::clamp(0.5f * (dbL - dbR) / denominator, -0.5f, 0.5f) : 0.0f;
    return (static_cast<float>(bestBin) + offset) * binHz;
}

float ThdEstimator::estimateHarmonicThd(const float* signal, int numSamples, float fundamentalHz) const noexcept
{
    if (signal == nullptr || numSamples < 64 || fundamentalHz <= 0.0f || sampleRate_ <= 0.0f)
        return 0.0f;

    const int analysisSamples = std::min(numSamples, static_cast<int>(windowBuffer_.size()));
    double windowSum = 0.0;
    double totalEnergy = 0.0;
    for (int n = 0; n < analysisSamples; ++n)
    {
        const float window = static_cast<float>(0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * n / analysisSamples));
        windowBuffer_[static_cast<size_t>(n)] = window;
        windowSum += window;
        totalEnergy += static_cast<double>(signal[n]) * signal[n] * window * window;
    }
    if (windowSum <= 0.0 || std::sqrt(totalEnergy / windowSum) < kSquelchThreshold)
        return 0.0f;

    double harmonicEnergy = 0.0;
    double fundamentalEnergy = 0.0;
    for (int order = 1; order <= 5; ++order)
    {
        const double frequency = static_cast<double>(fundamentalHz) * order;
        if (frequency >= sampleRate_ * 0.5)
            break;
        const double omega = 2.0 * std::numbers::pi * frequency / sampleRate_;
        const double coefficient = 2.0 * std::cos(omega);
        double s1 = 0.0;
        double s2 = 0.0;
        for (int n = 0; n < analysisSamples; ++n)
        {
            const double sample = static_cast<double>(signal[n]) * windowBuffer_[static_cast<size_t>(n)];
            const double s0 = sample + coefficient * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        const double power = std::max(0.0, s1 * s1 + s2 * s2 - coefficient * s1 * s2);
        const double amplitude = 2.0 * std::sqrt(power) / windowSum;
        const double energy = amplitude * amplitude;
        if (order == 1)
            fundamentalEnergy = energy;
        else
            harmonicEnergy += energy;
    }
    if (fundamentalEnergy <= 1.0e-14)
        return 0.0f;
    const float thd = static_cast<float>(std::sqrt(harmonicEnergy / fundamentalEnergy) * 100.0);
    return thd < 0.05f ? 0.0f : std::clamp(thd, 0.0f, 100.0f);
}

void ThdEstimator::evaluateCoherenceFrame(ChannelState& state, bool coldSnapAllowed) noexcept
{
    double sumCleanSq = 0.0;
    double sumSatSq = 0.0;
    cohCleanFft_.fill(0.0f);
    cohSatFft_.fill(0.0f);

    for (int i = 0; i < kCohFftSize; ++i)
    {
        const int idx = (state.ringPos + i) & (kCohFftSize - 1);
        const float w = cohWindow_[static_cast<size_t>(i)];
        const float c = flushDenormal(state.cleanRing[static_cast<size_t>(idx)]);
        const float s = flushDenormal(state.satRing[static_cast<size_t>(idx)]);
        cohCleanFft_[static_cast<size_t>(i)] = c * w;
        cohSatFft_[static_cast<size_t>(i)] = s * w;
        sumCleanSq += static_cast<double>(c) * static_cast<double>(c);
        sumSatSq += static_cast<double>(s) * static_cast<double>(s);
    }

    const float frameCarrierRms = static_cast<float>(std::sqrt(sumCleanSq / static_cast<double>(kCohFftSize)));
    const double frameSatRms = std::sqrt(sumSatSq / static_cast<double>(kCohFftSize));
    const double dtHop = static_cast<double>(kCohHopSize) / sampleRate_;
    const float alphaRms = static_cast<float>(std::exp(-dtHop / kDefaultTauSeconds));
    state.carrierRms = (state.firstFrame && coldSnapAllowed)
        ? frameCarrierRms
        : (alphaRms * state.carrierRms + (1.0f - alphaRms) * frameCarrierRms);

    // Always evaluate and advance the finite circular cross-spectrum window so
    // silence and decay tails flush stale loud frames without threshold gating.
    cohFft_.performRealOnlyForwardTransform(cohCleanFft_.data(), true);
    cohFft_.performRealOnlyForwardTransform(cohSatFft_.data(), true);

    const auto* specX = reinterpret_cast<const std::complex<float>*>(cohCleanFft_.data());
    const auto* specY = reinterpret_cast<const std::complex<float>*>(cohSatFft_.data());

    const size_t slot = static_cast<size_t>(state.histPos);
    state.histPos = (state.histPos + 1) % kCohFrames;

    double totalInputPower = 0.0;
    double totalLinPower = 0.0;
    double totalDistPower = 0.0;

    // Exclude DC (0) and Nyquist (kCohFftSize / 2) to prevent 5Hz AC-coupling edge leakage
    for (int k = 1; k < kCohFftSize / 2; ++k)
    {
        const double xr = static_cast<double>(specX[k].real());
        const double xi = static_cast<double>(specX[k].imag());
        const double yr = static_cast<double>(specY[k].real());
        const double yi = static_cast<double>(specY[k].imag());

        const size_t bk = static_cast<size_t>(k);
        state.histPxx[slot][bk] = xr * xr + xi * xi;
        state.histPyy[slot][bk] = yr * yr + yi * yi;
        state.histPxyRe[slot][bk] = yr * xr + yi * xi;
        state.histPxyIm[slot][bk] = yi * xr - yr * xi;

        double sxx = 0.0;
        double syy = 0.0;
        double sxyRe = 0.0;
        double sxyIm = 0.0;
        for (int m = 0; m < kCohFrames; ++m)
        {
            const size_t fm = static_cast<size_t>(m);
            sxx += state.histPxx[fm][bk];
            syy += state.histPyy[fm][bk];
            sxyRe += state.histPxyRe[fm][bk];
            sxyIm += state.histPxyIm[fm][bk];
        }

        const double sxySq = sxyRe * sxyRe + sxyIm * sxyIm;
        const double coherentPower = (sxx > 1.0e-30) ? std::min(syy, sxySq / sxx) : 0.0;
        const double rawDiff = syy - coherentPower;
        const double nonlinPower = (rawDiff > syy * 1.0e-12) ? rawDiff : 0.0;
        totalInputPower += sxx;
        totalLinPower += coherentPower;
        totalDistPower += nonlinPower;
    }

    // Smooth physical Wiener floor regularization keyed to TRUE input power (Sxx):
    // prevents output remanence DC/tail from keeping Sxy^2/Sxx alive when input stops.
    constexpr double kParsevalPerFrame = 0.375 * 0.5 * static_cast<double>(kCohFftSize) * static_cast<double>(kCohFftSize);
    constexpr double kFloorPower = static_cast<double>(kCohFrames) * kParsevalPerFrame * kReferenceFloorRms * kReferenceFloorRms;

    float targetThd = 0.0f;
    if (totalInputPower > 1.0e-30 && totalLinPower > 1.0e-30)
    {
        const double wienerWeight = totalInputPower / (totalInputPower + kFloorPower);
        const double ratio = std::sqrt(totalDistPower / (totalLinPower + kFloorPower)) * wienerWeight;
        targetThd = static_cast<float>(std::clamp(ratio * 100.0, 0.0, 100.0));
    }

    const float frameDistRms = static_cast<float>(frameSatRms * std::min(1.0, static_cast<double>(targetThd) * 0.01));
    state.distortionRms = (state.firstFrame && coldSnapAllowed)
        ? frameDistRms
        : (alphaRms * state.distortionRms + (1.0f - alphaRms) * frameDistRms);

    if (state.firstFrame && coldSnapAllowed)
    {
        state.thdPercent = targetThd;
        state.firstFrame = false;
    }
    else
    {
        state.firstFrame = false;
        const float alphaAttack = static_cast<float>(std::exp(-dtHop / kDefaultTauSeconds));
        const float alphaRelease = static_cast<float>(std::exp(-dtHop / 0.180));
        const float alpha = (targetThd > state.thdPercent) ? alphaAttack : alphaRelease;
        state.thdPercent = alpha * state.thdPercent + (1.0f - alpha) * targetThd;
    }

    if (state.thdPercent < kDenormalThreshold)
        state.thdPercent = 0.0f;
}

void ThdEstimator::processChannel(ChannelState& state, const float* cleanIn, const float* satOut, int numSamples) noexcept
{
    if (cleanIn == nullptr || satOut == nullptr || numSamples <= 0)
        return;

    const bool coldSnapAllowed = (numSamples >= 1024);

    for (int i = 0; i < numSamples; ++i)
    {
        state.cleanRing[static_cast<size_t>(state.ringPos)] = cleanIn[i];
        state.satRing[static_cast<size_t>(state.ringPos)] = satOut[i];
        state.ringPos = (state.ringPos + 1) & (kCohFftSize - 1);
        ++state.hopCounter;
        if (state.filledSamples < kCohFftSize)
            ++state.filledSamples;

        if (state.hopCounter >= kCohHopSize)
        {
            state.hopCounter = 0;
            if (state.filledSamples >= kCohFftSize)
                evaluateCoherenceFrame(state, coldSnapAllowed);
        }
    }
}

void ThdEstimator::process(const float* cleanInL, const float* cleanInR,
                           const float* satOutL, const float* satOutR,
                           int numSamples) noexcept
{
    if (numSamples <= 0)
        return;

    if (cleanInL != nullptr && satOutL != nullptr)
        processChannel(stateL_, cleanInL, satOutL, numSamples);

    if (cleanInR != nullptr && satOutR != nullptr)
        processChannel(stateR_, cleanInR, satOutR, numSamples);
    else
    {
        stateR_.thdPercent = 0.0f;
        stateR_.carrierRms = 0.0f;
        stateR_.distortionRms = 0.0f;
    }
}

void ThdEstimator::processSample(float cleanInL, float cleanInR,
                                 float satOutL, float satOutR) noexcept
{
    float cL[1] = {cleanInL};
    float cR[1] = {cleanInR};
    float sL[1] = {satOutL};
    float sR[1] = {satOutR};
    process(cL, cR, sL, sR, 1);
}

float ThdEstimator::getThdPercentL() const noexcept
{
    return (stateL_.thdPercent < kDenormalThreshold) ? 0.0f : stateL_.thdPercent;
}

float ThdEstimator::getThdPercentR() const noexcept
{
    return (stateR_.thdPercent < kDenormalThreshold) ? 0.0f : stateR_.thdPercent;
}

float ThdEstimator::getThdPercent() const noexcept
{
    return std::max(getThdPercentL(), getThdPercentR());
}

float ThdEstimator::estimateToneThd(const float* signal, int numSamples, float fundamentalHz) const noexcept
{
    return estimateHarmonicThd(signal, numSamples, fundamentalHz);
}

} // namespace tapedb
