#include "tapedb/Saturation3dEngine.hpp"

#include <cmath>
#include <numbers>
#include <stdexcept>
#include <algorithm>

namespace tapedb
{

namespace
{

// Savitzky-Golay quadratic regularized slopes filter (window = 15, poly = 2)
constexpr float kSgCoeffs[15] = {
    -0.0705882353f, -0.0117647059f, 0.0380090498f, 0.0787330317f,
     0.1104072398f,  0.1330316742f, 0.1466063348f, 0.1511312217f,
     0.1466063348f,  0.1330316742f, 0.1104072398f, 0.0787330317f,
     0.0380090498f, -0.0117647059f, -0.0705882353f
};

// In-place Radix-2 Cooley-Tukey FFT/IFFT
void radix2Fft(std::vector<std::complex<float>>& a, bool invert)
{
    const size_t n = a.size();
    if (n <= 1) return;

    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
        {
            j ^= bit;
        }
        j ^= bit;
        if (i < j)
        {
            std::swap(a[i], a[j]);
        }
    }

    const float sign = invert ? 1.0f : -1.0f;
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const float angle = sign * 2.0f * static_cast<float>(std::numbers::pi) / static_cast<float>(len);
        const std::complex<float> wlen(std::cos(angle), std::sin(angle));
        for (size_t i = 0; i < n; i += len)
        {
            std::complex<float> w(1.0f, 0.0f);
            for (size_t j = 0; j < len / 2; ++j)
            {
                const std::complex<float> u = a[i + j];
                const std::complex<float> v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }

    if (invert)
    {
        const float invN = 1.0f / static_cast<float>(n);
        for (size_t i = 0; i < n; ++i)
        {
            a[i] *= invN;
        }
    }
}

void resampleIrToHost(const std::vector<float>& source, double sourceRate, double hostRate,
                      std::array<float, Saturation3dEngine::kFirTaps>& output)
{
    output.fill(0.0f);
    if (source.empty() || sourceRate <= 0.0 || hostRate <= 0.0)
        return;
    const double ratio = sourceRate / hostRate;
    const int count = std::min(static_cast<int>(source.size()), Saturation3dEngine::kFirTaps);
    for (int n = 0; n < count; ++n)
    {
        const double pos = static_cast<double>(n) * ratio;
        const int i0 = static_cast<int>(pos);
        const int i1 = std::min(i0 + 1, static_cast<int>(source.size()) - 1);
        const float frac = static_cast<float>(pos - static_cast<double>(i0));
        output[static_cast<size_t>(n)] = (1.0f - frac) * source[static_cast<size_t>(i0)] + frac * source[static_cast<size_t>(i1)];
    }
}

void applyLowFrequencySaturationWeight(std::array<float, Saturation3dEngine::kFirTaps>& taps, double sampleRate)
{
    constexpr size_t N_FFT = 1024;
    std::vector<std::complex<float>> spectrum(N_FFT, {0.0f, 0.0f});
    for (size_t n = 0; n < taps.size(); ++n)
        spectrum[n] = taps[n];
    radix2Fft(spectrum, false);
    for (size_t k = 0; k <= N_FFT / 2; ++k)
    {
        const float f = static_cast<float>(k) * static_cast<float>(sampleRate * 0.5) / static_cast<float>(N_FFT / 2);
        float weight = 1.0f;
        if (f > 150.0f && f < 350.0f)
        {
            const float u = (std::log2(f) - std::log2(150.0f)) / (std::log2(350.0f) - std::log2(150.0f));
            weight = 3.0f * u * u - 2.0f * u * u * u;
        }
        else if (f <= 150.0f)
            weight = 0.0f;
        spectrum[k] *= weight;
        if (k > 0 && k < N_FFT / 2)
            spectrum[N_FFT - k] = std::conj(spectrum[k]);
    }
    radix2Fft(spectrum, true);
    for (size_t n = 0; n < taps.size(); ++n)
        taps[n] = spectrum[n].real();
}

// Synthesizes a minimum-phase FIR from log-spaced frequency response points
void synthesizeMinPhaseFirKernel(const float* gridFreqs, const float* deltaDb, int nFreqs,
                                double sampleRate, float* outTaps, int numTaps = Saturation3dEngine::kFirTaps)
{
    constexpr size_t N_FFT = 4096;
    constexpr size_t N_SPEC = N_FFT / 2 + 1; // 2049

    std::vector<float> magDb(N_SPEC);
    const float freqNyquist = static_cast<float>(sampleRate * 0.5);

    // Linear interpolation onto linear frequency grid
    for (size_t m = 0; m < N_SPEC; ++m)
    {
        const float f = static_cast<float>(m) * freqNyquist / static_cast<float>(N_SPEC - 1);

        auto it = std::lower_bound(gridFreqs, gridFreqs + nFreqs, f);
        int idx = static_cast<int>(it - gridFreqs);
        float dVal = 0.0f;
        if (idx <= 0)
        {
            dVal = deltaDb[0];
        }
        else if (idx >= nFreqs)
        {
            dVal = deltaDb[nFreqs - 1];
        }
        else
        {
            float f0 = gridFreqs[idx - 1];
            float f1 = gridFreqs[idx];
            float frac = (f - f0) / (f1 - f0);
            dVal = (1.0f - frac) * deltaDb[idx - 1] + frac * deltaDb[idx];
        }

        magDb[m] = std::clamp(dVal, -80.0f, 20.0f);
    }

    // Build symmetric log-magnitude spectrum
    std::vector<std::complex<float>> logSpec(N_FFT);
    for (size_t m = 0; m < N_SPEC; ++m)
    {
        float magLin = std::pow(10.0f, magDb[m] * 0.05f);
        logSpec[m] = std::complex<float>(std::log(std::max(magLin, 1.0e-6f)), 0.0f);
    }
    for (size_t m = 1; m < N_SPEC - 1; ++m)
    {
        logSpec[N_FFT - m] = logSpec[m];
    }

    // Real cepstrum via IFFT
    radix2Fft(logSpec, true);

    // Minimum-phase causal folding window
    std::vector<std::complex<float>> minCep(N_FFT, std::complex<float>(0.0f, 0.0f));
    minCep[0] = logSpec[0].real();
    for (size_t m = 1; m < N_FFT / 2; ++m)
    {
        minCep[m] = std::complex<float>(2.0f * logSpec[m].real(), 0.0f);
    }
    minCep[N_FFT / 2] = std::complex<float>(logSpec[N_FFT / 2].real(), 0.0f);

    // Minimum-phase spectrum via FFT
    radix2Fft(minCep, false);

    for (size_t m = 0; m < N_FFT; ++m)
    {
        minCep[m] = std::exp(minCep[m]);
    }

    // Minimum-phase impulse response via IFFT
    radix2Fft(minCep, true);

    // Window first numTaps taps with gentle Hann-tapered tail (last 32 taps)
    const int taperLen = std::min(32, numTaps / 8);
    const int taperStart = numTaps - taperLen;
    for (int n = 0; n < numTaps; ++n)
    {
        float win = 1.0f;
        if (n >= taperStart)
        {
            float arg = static_cast<float>(n - taperStart) / static_cast<float>(taperLen) * static_cast<float>(std::numbers::pi);
            win = 0.5f * (1.0f + std::cos(arg));
        }
        outTaps[n] = minCep[n].real() * win;
    }
}

// Robert Bristow-Johnson Audio EQ Cookbook Peaking Biquad
inline Saturation3dEngine::BiquadCoeffs designPeakingBiquad(float f0, float gainDb, float Q, double sampleRate) noexcept
{
    Saturation3dEngine::BiquadCoeffs coeffs;
    if (std::abs(gainDb) < 1.0e-4f || f0 <= 0.0f || f0 >= static_cast<float>(sampleRate * 0.499))
    {
        coeffs.b0 = 1.0f; coeffs.b1 = 0.0f; coeffs.b2 = 0.0f;
        coeffs.a1 = 0.0f; coeffs.a2 = 0.0f;
        return coeffs;
    }

    const double w0 = 2.0 * std::numbers::pi * static_cast<double>(f0) / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double A = std::pow(10.0, static_cast<double>(gainDb) / 40.0);
    const double alpha = sinW0 / (2.0 * static_cast<double>(Q));

    const double b0 = 1.0 + alpha * A;
    const double b1 = -2.0 * cosW0;
    const double b2 = 1.0 - alpha * A;
    const double a0 = 1.0 + alpha / A;
    const double a1 = -2.0 * cosW0;
    const double a2 = 1.0 - alpha / A;

    const float invA0 = static_cast<float>(1.0 / a0);
    coeffs.b0 = static_cast<float>(b0) * invA0;
    coeffs.b1 = static_cast<float>(b1) * invA0;
    coeffs.b2 = static_cast<float>(b2) * invA0;
    coeffs.a1 = static_cast<float>(a1) * invA0;
    coeffs.a2 = static_cast<float>(a2) * invA0;
    return coeffs;
}

// RBJ High Shelving Biquad
inline Saturation3dEngine::BiquadCoeffs designHighShelfBiquad(float f0, float gainDb, float S, double sampleRate) noexcept
{
    Saturation3dEngine::BiquadCoeffs coeffs;
    if (std::abs(gainDb) < 1.0e-4f || f0 <= 0.0f || f0 >= static_cast<float>(sampleRate * 0.499))
    {
        coeffs.b0 = 1.0f; coeffs.b1 = 0.0f; coeffs.b2 = 0.0f;
        coeffs.a1 = 0.0f; coeffs.a2 = 0.0f;
        return coeffs;
    }

    const double w0 = 2.0 * std::numbers::pi * static_cast<double>(f0) / sampleRate;
    const double cosW0 = std::cos(w0);
    const double sinW0 = std::sin(w0);
    const double A = std::pow(10.0, static_cast<double>(gainDb) / 40.0);
    const double alpha = 0.5 * sinW0 * std::sqrt((A + 1.0 / A) * (1.0 / static_cast<double>(S) - 1.0) + 2.0);
    const double twoSqrtAAlpha = 2.0 * std::sqrt(A) * alpha;

    const double b0 = A * ((A + 1.0) + (A - 1.0) * cosW0 + twoSqrtAAlpha);
    const double b1 = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosW0);
    const double b2 = A * ((A + 1.0) + (A - 1.0) * cosW0 - twoSqrtAAlpha);
    const double a0 = (A + 1.0) - (A - 1.0) * cosW0 + twoSqrtAAlpha;
    const double a1 = 2.0 * ((A - 1.0) - (A + 1.0) * cosW0);
    const double a2 = (A + 1.0) - (A - 1.0) * cosW0 - twoSqrtAAlpha;

    const float invA0 = static_cast<float>(1.0 / a0);
    coeffs.b0 = static_cast<float>(b0) * invA0;
    coeffs.b1 = static_cast<float>(b1) * invA0;
    coeffs.b2 = static_cast<float>(b2) * invA0;
    coeffs.a1 = static_cast<float>(a1) * invA0;
    coeffs.a2 = static_cast<float>(a2) * invA0;
    return coeffs;
}

} // namespace

// =============================================================================
// Construction & Lifecycle
// =============================================================================

Saturation3dEngine::Saturation3dEngine() noexcept
{
    // Default initialisation: identity FIR kernel for all tables across channels
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        for (int k = 0; k < kLutLevels; ++k)
        {
            firTables_[ch][k].fill(0.0f);
            firTables_[ch][k][0] = 1.0f;
        }
        firOverdriveAsymptotic_[ch].fill(0.0f);
        firOverdriveAsymptotic_[ch][0] = 1.0f;
    }

    for (auto& ch : channels_)
    {
        ch.currentTaps.fill(0.0f);
        ch.currentTaps[0] = 1.0f;
        ch.targetTaps.fill(0.0f);
        ch.targetTaps[0] = 1.0f;
        ch.tapStep.fill(0.0f);
        ch.history.fill(0.0f);
        for (int b = 0; b < ChannelContext::kNumBands; ++b)
        {
            ch.biquadCurrentCoeffs[b] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
            ch.biquadTargetCoeffs[b] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
            ch.biquadStepCoeffs[b] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        }
    }
}

void Saturation3dEngine::prepare(double sampleRate, int maxBlockSize, int numChannels)
{
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 96000.0;
    maxBlockSize_ = std::max(1, maxBlockSize);
    numChannels_ = std::clamp(numChannels, 1, kMaxChannels);

    updateAlpha();
    reset();

    if (hasLut_)
    {
        recalculateTables();
    }

    prepared_ = true;
}

void Saturation3dEngine::reset() noexcept
{
    for (auto& ch : channels_)
    {
        ch.history.fill(0.0f);
        ch.writePos = 0;
        ch.envelopeState = 0.0f;
        ch.currentLevelVu = kMinLevelVu;
        ch.currentRmsDbfs = -120.0f;

        // Reset to identity taps
        ch.currentTaps.fill(0.0f);
        ch.currentTaps[0] = 1.0f;
        ch.targetTaps.fill(0.0f);
        ch.targetTaps[0] = 1.0f;
        ch.tapStep.fill(0.0f);

        for (int b = 0; b < ChannelContext::kNumBands; ++b)
        {
            ch.biquadStates[b] = { 0.0f, 0.0f };
            ch.biquadCurrentCoeffs[b] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
            ch.biquadTargetCoeffs[b] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f };
            ch.biquadStepCoeffs[b] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
        }
    }
}

void Saturation3dEngine::updateAlpha() noexcept
{
    detectorAlpha_ = static_cast<float>(std::exp(-1.0 / (sampleRate_ * kTauSeconds)));
}

// =============================================================================
// LUT Loading & Table Synthesis
// =============================================================================

void Saturation3dEngine::loadFromPackage(const TapeDbPackage& package)
{
    if (package.hasGroundTruthCurves())
    {
        loadGroundTruth(package, sampleRate_);
    }
    else
    {
        loadLut(package.getSaturation3d(), package.getCalibration().nominal0vuRmsDbfs, sampleRate_);
    }
}

void Saturation3dEngine::loadGroundTruth(const TapeDbPackage& package, double sampleRate)
{
    const auto& gt = package.getGroundTruthCurves();
    if (gt.steps.empty() || gt.frequencies.empty())
    {
        loadLut(package.getSaturation3d(), package.getCalibration().nominal0vuRmsDbfs, sampleRate);
        return;
    }

    if (sampleRate > 0.0)
    {
        sampleRate_ = sampleRate;
        updateAlpha();
    }

    nominal0vuRmsDbfs_ = package.getCalibration().nominal0vuRmsDbfs;

    // 1. Build log-spaced frequency grid points covering full Nyquist [15 Hz, Nyquist]
    const float nyquistHz = static_cast<float>(sampleRate_ * 0.5);
    gridFreqs_.resize(kLutFreqs);
    for (int j = 0; j < kLutFreqs; ++j)
    {
        const float u = static_cast<float>(j) / static_cast<float>(kLutFreqs - 1);
        gridFreqs_[j] = 15.0f * std::pow(nyquistHz / 15.0f, u);
    }

    // 2. Precalculate head bump biquad magnitude response at each grid frequency
    const auto& hb = package.getHeadBump();
    std::vector<float> mBump(kLutFreqs, 0.0f);
    if (hb.hasBump && std::abs(hb.gainDb) > 1.0e-4f)
    {
        const double w0 = 2.0 * std::numbers::pi * static_cast<double>(hb.centerFrequencyHz) / sampleRate_;
        const double A = std::pow(10.0, static_cast<double>(hb.gainDb) / 40.0);
        const double alpha = std::sin(w0) / (2.0 * static_cast<double>(hb.qFactor));
        const double b0 = 1.0 + alpha * A;
        const double b1 = -2.0 * std::cos(w0);
        const double b2 = 1.0 - alpha * A;
        const double a0 = 1.0 + alpha / A;
        const double a1 = -2.0 * std::cos(w0);
        const double a2 = 1.0 - alpha / A;

        for (int j = 0; j < kLutFreqs; ++j)
        {
            const double w = 2.0 * std::numbers::pi * static_cast<double>(gridFreqs_[j]) / sampleRate_;
            const double cosW = std::cos(w);
            const double cos2W = std::cos(2.0 * w);
            const double sinW = std::sin(w);
            const double sin2W = std::sin(2.0 * w);
            const double numR = b0 + b1 * cosW + b2 * cos2W;
            const double numI = -(b1 * sinW + b2 * sin2W);
            const double denR = a0 + a1 * cosW + a2 * cos2W;
            const double denI = -(a1 * sinW + a2 * sin2W);
            const double magSq = (numR * numR + numI * numI) / (denR * denR + denI * denI);
            mBump[j] = static_cast<float>(10.0 * std::log10(std::max(1.0e-12, magSq)));
        }
    }

    // 3. Differential 3D Saturation: reference level of the linear ESS sweep,
    // taken from the package metadata (falls back to the spec default -2.0 VU)
    const float kRefLevelVu = package.hasLinearResponse()
        ? package.getLinearResponse().referenceLevelVu
        : -2.0f;
    const GroundTruthFanStep* sRefLower = &gt.steps[0];
    const GroundTruthFanStep* sRefUpper = &gt.steps.back();
    for (size_t s = 0; s < gt.steps.size(); ++s)
    {
        if (gt.steps[s].levelVu <= kRefLevelVu)
            sRefLower = &gt.steps[s];
        if (gt.steps[s].levelVu >= kRefLevelVu)
        {
            sRefUpper = &gt.steps[s];
            break;
        }
    }
    const float fracRef = (sRefUpper->levelVu > sRefLower->levelVu)
        ? std::clamp((kRefLevelVu - sRefLower->levelVu) / (sRefUpper->levelVu - sRefLower->levelVu), 0.0f, 1.0f)
        : 0.0f;

    deltaMatrix_.resize(static_cast<size_t>(kLutLevels * kLutFreqs));

    // 4. Synthesize independent per-channel FIR tables (ch 0 = Left, ch 1 = Right)
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        auto getChannelMag = [ch](const GroundTruthFanStep* step, size_t idx) -> float {
            if (ch == 0 && !step->magLeftNorm.empty() && idx < step->magLeftNorm.size())
                return step->magLeftNorm[idx];
            if (ch == 1 && !step->magRightNorm.empty() && idx < step->magRightNorm.size())
                return step->magRightNorm[idx];
            if (idx < step->magStereoNorm.size())
                return step->magStereoNorm[idx];
            return 0.0f;
        };

        // Compute reference magnitude profile at -2.0 VU for this channel
        std::vector<float> magRefGrid(kLutFreqs);
        for (int j = 0; j < kLutFreqs; ++j)
        {
            const float fj = gridFreqs_[j];
            auto itLower = std::lower_bound(gt.frequencies.begin(), gt.frequencies.end(), fj);
            size_t idxL = std::clamp(static_cast<size_t>(itLower - gt.frequencies.begin()), static_cast<size_t>(1), gt.frequencies.size() - 1);
            float f0L = gt.frequencies[idxL - 1];
            float f1L = gt.frequencies[idxL];
            float fracFreq = (f1L > f0L) ? (fj - f0L) / (f1L - f0L) : 0.0f;

            float mLower = (1.0f - fracFreq) * getChannelMag(sRefLower, idxL - 1) + fracFreq * getChannelMag(sRefLower, idxL);
            float mUpper = (1.0f - fracFreq) * getChannelMag(sRefUpper, idxL - 1) + fracFreq * getChannelMag(sRefUpper, idxL);
            magRefGrid[j] = (1.0f - fracRef) * mLower + fracRef * mUpper;
        }

        const float minMeasuredVu = gt.steps.front().levelVu;
        const float maxMeasuredVu = gt.steps.back().levelVu;
        bool hasStoredStepIr = false;
        auto stepIrForChannel = [&](const GroundTruthFanStep* step, std::array<float, kFirTaps>& out) {
            const auto& ir = ch == 0 ? step->irDeltaLeft : step->irDeltaRight;
            if (ir.empty())
                return false;
            resampleIrToHost(ir, static_cast<double>(gt.sampleRate), sampleRate_, out);
            return true;
        };
        auto interpolatedStepIr = [&](float levelVu, std::array<float, kFirTaps>& out) {
            if (levelVu <= minMeasuredVu)
                return stepIrForChannel(&gt.steps.front(), out);
            if (levelVu >= maxMeasuredVu)
                return stepIrForChannel(&gt.steps.back(), out);
            const GroundTruthFanStep* lower = &gt.steps.front();
            const GroundTruthFanStep* upper = &gt.steps.back();
            for (const auto& step : gt.steps)
            {
                if (step.levelVu <= levelVu) lower = &step;
                if (step.levelVu >= levelVu) { upper = &step; break; }
            }
            std::array<float, kFirTaps> lowerIr{};
            std::array<float, kFirTaps> upperIr{};
            if (!stepIrForChannel(lower, lowerIr) || !stepIrForChannel(upper, upperIr))
                return false;
            const float frac = upper->levelVu > lower->levelVu
                ? std::clamp((levelVu - lower->levelVu) / (upper->levelVu - lower->levelVu), 0.0f, 1.0f) : 0.0f;
            for (size_t n = 0; n < out.size(); ++n)
                out[n] = (1.0f - frac) * lowerIr[n] + frac * upperIr[n];
            return true;
        };
        std::array<float, kFirTaps> firstStoredIr{};
        hasStoredStepIr = interpolatedStepIr(minMeasuredVu, firstStoredIr);

        // Precompute magnitude curves at maxMeasuredVu and previous measured step for physical derivative
        const GroundTruthFanStep* sMaxMeasured = &gt.steps.back();
        const GroundTruthFanStep* sPrevMeasured = (gt.steps.size() >= 2) ? &gt.steps[gt.steps.size() - 2] : sMaxMeasured;
        const float dL_meas = std::max(0.1f, maxMeasuredVu - sPrevMeasured->levelVu);

        std::vector<float> magMaxGrid(kLutFreqs);
        std::vector<float> magPrevGrid(kLutFreqs);
        std::vector<float> rawSlopes(kLutFreqs);

        for (int j = 0; j < kLutFreqs; ++j)
        {
            const float fj = gridFreqs_[j];
            auto itLower = std::lower_bound(gt.frequencies.begin(), gt.frequencies.end(), fj);
            size_t idxL = std::clamp(static_cast<size_t>(itLower - gt.frequencies.begin()), static_cast<size_t>(1), gt.frequencies.size() - 1);
            float f0L = gt.frequencies[idxL - 1];
            float f1L = gt.frequencies[idxL];
            float fracFreq = (f1L > f0L) ? (fj - f0L) / (f1L - f0L) : 0.0f;

            magMaxGrid[j] = (1.0f - fracFreq) * getChannelMag(sMaxMeasured, idxL - 1) + fracFreq * getChannelMag(sMaxMeasured, idxL);
            magPrevGrid[j] = (1.0f - fracFreq) * getChannelMag(sPrevMeasured, idxL - 1) + fracFreq * getChannelMag(sPrevMeasured, idxL);
            rawSlopes[j] = (magMaxGrid[j] - magPrevGrid[j]) / dL_meas;
        }

        // Savitzky-Golay quadratic filter (window=15, poly=2) across log-frequency
        // Matches TapeTwin (tape_3d.py) to regularize physical compression slope
        std::vector<float> regSlopes(kLutFreqs);
        for (int j = 0; j < kLutFreqs; ++j)
        {
            float sum = 0.0f;
            for (int r = -7; r <= 7; ++r)
            {
                int idx = std::clamp(j + r, 0, kLutFreqs - 1);
                sum += kSgCoeffs[r + 7] * rawSlopes[idx];
            }
            regSlopes[j] = sum;
        }

        if (ch == 0)
        {
            regularizedSlopes_ = regSlopes;
        }

        std::vector<std::vector<float>> residualGrid(kLutLevels, std::vector<float>(kLutFreqs, 0.0f));

        for (int k = 0; k < kLutLevels; ++k)
        {
            const float levelVu = kMinLevelVu + static_cast<float>(k) * (kMaxLevelVu - kMinLevelVu) / static_cast<float>(kLutLevels - 1);

            for (int j = 0; j < kLutFreqs; ++j)
            {
                float magInterp = 0.0f;
                if (levelVu >= maxMeasuredVu)
                {
                    // Soft Tanh Hermite Continuation matching TapeTwin (tape_3d.py):
                    // Starts smoothly at maxMeasuredVu (+6 VU) and progresses through +12 VU
                    const float dL = levelVu - maxMeasuredVu;
                    const float tau = kOverdriveKneeVu * std::tanh(dL / kOverdriveKneeVu);
                    magInterp = magMaxGrid[j] + regSlopes[j] * tau;
                }
                else if (levelVu <= minMeasuredVu)
                {
                    // Linear small-signal regime matching TapeTwin: constant baseline below min measured level
                    const float fj = gridFreqs_[j];
                    auto itLower = std::lower_bound(gt.frequencies.begin(), gt.frequencies.end(), fj);
                    size_t idxL = std::clamp(static_cast<size_t>(itLower - gt.frequencies.begin()), static_cast<size_t>(1), gt.frequencies.size() - 1);
                    float f0L = gt.frequencies[idxL - 1];
                    float f1L = gt.frequencies[idxL];
                    float fracFreq = (f1L > f0L) ? (fj - f0L) / (f1L - f0L) : 0.0f;
                    const GroundTruthFanStep* sMinMeasured = &gt.steps.front();
                    magInterp = (1.0f - fracFreq) * getChannelMag(sMinMeasured, idxL - 1) + fracFreq * getChannelMag(sMinMeasured, idxL);
                }
                else
                {
                    // Monotonic interpolation between measured steps
                    const GroundTruthFanStep* sLower = &gt.steps[0];
                    const GroundTruthFanStep* sUpper = &gt.steps.back();
                    for (size_t s = 0; s < gt.steps.size(); ++s)
                    {
                        if (gt.steps[s].levelVu <= levelVu)
                            sLower = &gt.steps[s];
                        if (gt.steps[s].levelVu >= levelVu)
                        {
                            sUpper = &gt.steps[s];
                            break;
                        }
                    }
                    const float fracLevel = (sUpper->levelVu > sLower->levelVu)
                        ? std::clamp((levelVu - sLower->levelVu) / (sUpper->levelVu - sLower->levelVu), 0.0f, 1.0f)
                        : 0.0f;

                    const float fj = gridFreqs_[j];
                    auto itLower = std::lower_bound(gt.frequencies.begin(), gt.frequencies.end(), fj);
                    size_t idxL = std::clamp(static_cast<size_t>(itLower - gt.frequencies.begin()), static_cast<size_t>(1), gt.frequencies.size() - 1);
                    float f0L = gt.frequencies[idxL - 1];
                    float f1L = gt.frequencies[idxL];
                    float fracFreq = (f1L > f0L) ? (fj - f0L) / (f1L - f0L) : 0.0f;

                    float magLower = (1.0f - fracFreq) * getChannelMag(sLower, idxL - 1) + fracFreq * getChannelMag(sLower, idxL);
                    float magUpper = (1.0f - fracFreq) * getChannelMag(sUpper, idxL - 1) + fracFreq * getChannelMag(sUpper, idxL);
                    magInterp = (1.0f - fracLevel) * magLower + fracLevel * magUpper;
                }

                // Differential saturation relative to -2.0 VU linear sweep baseline:
                // Delta(f, L) = H(f, L) - H(f, -2.0 VU)
                const float deltaRaw = magInterp - magRefGrid[j];
                const float lfWeight = computeLfWeight(gridFreqs_[j]);
                const float deltaEff = lfWeight * deltaRaw;

                if (ch == 0)
                {
                    deltaMatrix_[static_cast<size_t>(k * kLutFreqs + j)] = deltaEff;
                }

                // residualGrid stores target for differential 512-tap FIR
                residualGrid[k][j] = deltaEff;
            }

            // Infrasound stabilization below 15 Hz to eliminate DC step discontinuity
            int idx15 = 0;
            while (idx15 < kLutFreqs - 1 && gridFreqs_[idx15] < 15.0f)
            {
                ++idx15;
            }
            const float val15 = residualGrid[k][idx15];
            for (int j = 0; j < idx15; ++j)
            {
                residualGrid[k][j] = val15;
            }

            if (hasStoredStepIr && levelVu <= maxMeasuredVu)
            {
                std::array<float, kFirTaps> storedIr{};
                if (interpolatedStepIr(levelVu, storedIr))
                {
                    applyLowFrequencySaturationWeight(storedIr, sampleRate_);
                    firTables_[ch][k] = storedIr;
                }
                else
                    synthesizeMinPhaseFirKernel(gridFreqs_.data(), residualGrid[k].data(), kLutFreqs, sampleRate_, firTables_[ch][k].data());
            }
            else
                synthesizeMinPhaseFirKernel(gridFreqs_.data(), residualGrid[k].data(), kLutFreqs, sampleRate_, firTables_[ch][k].data());
        }

        // Asymptotic overdrive kernel when tau reaches kOverdriveKneeVu = 8.0 VU
        std::vector<float> overdriveResidual(kLutFreqs);
        for (int j = 0; j < kLutFreqs; ++j)
        {
            const float magOver = magMaxGrid[j] + regSlopes[j] * kOverdriveKneeVu;
            const float deltaRaw = magOver - magRefGrid[j];
            const float lfWeight = computeLfWeight(gridFreqs_[j]);
            overdriveResidual[j] = lfWeight * deltaRaw;
        }
        synthesizeMinPhaseFirKernel(gridFreqs_.data(), overdriveResidual.data(), kLutFreqs, sampleRate_, firOverdriveAsymptotic_[ch].data());
    }

    hasLut_ = true;
    prepared_ = true;
}

void Saturation3dEngine::loadLut(const Saturation3dSpec& spec, float nominal0vuRmsDbfs, double sampleRate)
{
    if (spec.nLevels != kLutLevels || spec.nFreqs != kLutFreqs)
    {
        throw std::runtime_error("Saturation3dEngine: unexpected grid dimensions " +
                                 std::to_string(spec.nLevels) + "x" + std::to_string(spec.nFreqs) +
                                 " (expected 64x128)");
    }

    if (spec.deltaMatrix.size() != static_cast<size_t>(kLutLevels * kLutFreqs))
    {
        throw std::runtime_error("Saturation3dEngine: deltaMatrix size mismatch: expected 8192 floats, got " +
                                 std::to_string(spec.deltaMatrix.size()));
    }

    if (sampleRate > 0.0)
    {
        sampleRate_ = sampleRate;
        updateAlpha();
    }

    nominal0vuRmsDbfs_ = nominal0vuRmsDbfs;
    gridFreqs_ = spec.gridFreqs;
    deltaMatrix_ = spec.deltaMatrix;

    // Regularize slopes at level 63 (+12 VU) using Savitzky-Golay (window = 15, poly = 2)
    const float dL = (kMaxLevelVu - kMinLevelVu) / static_cast<float>(kLutLevels - 1);
    std::vector<float> rawSlopes(kLutFreqs);
    for (int j = 0; j < kLutFreqs; ++j)
    {
        const float d63 = deltaMatrix_[63 * kLutFreqs + j];
        const float d62 = deltaMatrix_[62 * kLutFreqs + j];
        const float d61 = deltaMatrix_[61 * kLutFreqs + j];
        // 3-point asymmetric backward finite difference
        rawSlopes[j] = (3.0f * d63 - 4.0f * d62 + d61) / (2.0f * dL);
    }

    regularizedSlopes_.resize(kLutFreqs);
    for (int j = 0; j < kLutFreqs; ++j)
    {
        float sum = 0.0f;
        for (int r = -7; r <= 7; ++r)
        {
            int idx = std::clamp(j + r, 0, kLutFreqs - 1);
            sum += kSgCoeffs[r + 7] * rawSlopes[idx];
        }
        regularizedSlopes_[j] = sum;
    }

    recalculateTables();
    hasLut_ = true;
    prepared_ = true;
}

void Saturation3dEngine::recalculateTables()
{
    if (gridFreqs_.size() != kLutFreqs || deltaMatrix_.size() != kLutLevels * kLutFreqs)
    {
        return;
    }

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        // Level 0 (-24 VU): identically zero compression, exact delta impulse
        firTables_[ch][0].fill(0.0f);
        firTables_[ch][0][0] = 1.0f;

        // Levels 1 to 63: synthesize causal minimum-phase FIR from delta matrix
        for (int k = 1; k < kLutLevels; ++k)
        {
            const float* row = &deltaMatrix_[k * kLutFreqs];
            synthesizeMinPhaseFirKernel(gridFreqs_.data(), row, kLutFreqs, sampleRate_, firTables_[ch][k].data());
        }

        // Asymptotic overdrive kernel at tau = L_knee = 8.0 VU
        std::vector<float> overdriveDeltas(kLutFreqs);
        for (int j = 0; j < kLutFreqs; ++j)
        {
            overdriveDeltas[j] = deltaMatrix_[63 * kLutFreqs + j] + kOverdriveKneeVu * regularizedSlopes_[j];
        }
        synthesizeMinPhaseFirKernel(gridFreqs_.data(), overdriveDeltas.data(), kLutFreqs, sampleRate_,
                                    firOverdriveAsymptotic_[ch].data());
    }
}

// =============================================================================
// Mode & Parameters
// =============================================================================

void Saturation3dEngine::setMode(Saturation3dMode mode) noexcept
{
    mode_ = mode;
}

void Saturation3dEngine::setBypass(bool bypass) noexcept
{
    isBypassed_ = bypass;
}

void Saturation3dEngine::setDriveDb(float driveDb) noexcept
{
    driveDb_ = driveDb;
    driveGain_ = std::pow(10.0f, driveDb * 0.05f);
}

void Saturation3dEngine::setStereoLinked(bool linked) noexcept
{
    stereoLinked_ = linked;
}

// =============================================================================
// Tap & Coefficient Interpolation
// =============================================================================

void Saturation3dEngine::interpolateTargetTaps(int channel, float levelVu, std::array<float, kFirTaps>& outTaps) const noexcept
{
    const int ch = masterMode_ ? 0 : std::clamp(channel, 0, kMaxChannels - 1);
    if (levelVu <= kMinLevelVu)
    {
        outTaps = firTables_[ch][0];
        return;
    }

    if (levelVu <= kMaxLevelVu)
    {
        const float u = (levelVu - kMinLevelVu) * (static_cast<float>(kLutLevels - 1) / (kMaxLevelVu - kMinLevelVu));
        const int k = std::clamp(static_cast<int>(u), 0, kLutLevels - 2);
        const float t = u - static_cast<float>(k);

        const float* const tk0 = firTables_[ch][k].data();
        const float* const tk1 = firTables_[ch][k + 1].data();
        float* const out = outTaps.data();

#if defined(__clang__)
        #pragma clang loop vectorize(enable)
#endif
        for (int n = 0; n < kFirTaps; ++n)
        {
            out[n] = (1.0f - t) * tk0[n] + t * tk1[n];
        }
        return;
    }

    // Overdrive extrapolation beyond +12 VU: Soft Tanh Hermite Continuation
    const float dL = levelVu - kMaxLevelVu;
    const float tau = kOverdriveKneeVu * std::tanh(dL / kOverdriveKneeVu);
    const float tOverdrive = std::clamp(tau / kOverdriveKneeVu, 0.0f, 1.0f);

    const float* const tk63 = firTables_[ch][63].data();
    const float* const tkOver = firOverdriveAsymptotic_[ch].data();
    float* const out = outTaps.data();

#if defined(__clang__)
    #pragma clang loop vectorize(enable)
#endif
    for (int n = 0; n < kFirTaps; ++n)
    {
        out[n] = (1.0f - tOverdrive) * tk63[n] + tOverdrive * tkOver[n];
    }
}

void Saturation3dEngine::updateParametricTargetCoeffs(float levelVu, std::array<BiquadCoeffs, 6>& outCoeffs) const noexcept
{
    // Band 0: 500 Hz Peaking (Q = 1.0)
    // Band 1: 1500 Hz Peaking (Q = 1.2)
    // Band 2: 4000 Hz Peaking (Q = 1.2)
    // Band 3: 8000 Hz Peaking (Q = 1.4)
    // Band 4: 14000 Hz Peaking (Q = 1.5)
    // Band 5: 18000 Hz High Shelf (S = 1.0)
    constexpr float kFreqs[6] = { 500.0f, 1500.0f, 4000.0f, 8000.0f, 14000.0f, 18000.0f };
    constexpr float kQs[5] = { 1.0f, 1.2f, 1.2f, 1.4f, 1.5f };

    for (int b = 0; b < 5; ++b)
    {
        const float gainDb = evaluateDeltaDb(kFreqs[b], levelVu);
        outCoeffs[b] = designPeakingBiquad(kFreqs[b], gainDb, kQs[b], sampleRate_);
    }

    const float shelfGainDb = evaluateDeltaDb(kFreqs[5], levelVu);
    outCoeffs[5] = designHighShelfBiquad(kFreqs[5], shelfGainDb, 1.0f, sampleRate_);
}

// =============================================================================
// Real-Time Audio Processing
// =============================================================================

void Saturation3dEngine::process(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || !prepared_ || !hasLut_ || isBypassed_)
    {
        return;
    }

    juce::ScopedNoDenormals noDenormals;

    const int activeChannels = std::min(numChannels, numChannels_);
    const float alpha = detectorAlpha_;
    const float driveGain = driveGain_;

    // Handle Stereo Linked mode
    if (stereoLinked_ && activeChannels >= 2)
    {
        // Track linked envelope across Left and Right
        // True-RMS detection (mean-square one-pole): correct for any crest factor,
        // unlike a rectified-mean detector scaled by the sine form factor.
        float envMax = std::max(channels_[0].envelopeState, channels_[1].envelopeState);
        for (int i = 0; i < numSamples; ++i)
        {
            const float x0 = channelData[0][i] * driveGain;
            const float x1 = channelData[1][i] * driveGain;
            const float xMaxSq = std::max(x0 * x0, x1 * x1);
            envMax = (1.0f - alpha) * xMaxSq + alpha * envMax;
            if (envMax < 1.0e-30f) envMax = 0.0f;
        }
        channels_[0].envelopeState = envMax;
        channels_[1].envelopeState = envMax;

        const float vRms = std::sqrt(envMax);
        const float rmsDbfs = (vRms > 1.0e-6f) ? 20.0f * std::log10(vRms) : -120.0f;
        const float levelVu = rmsDbfs - nominal0vuRmsDbfs_;

        channels_[0].currentLevelVu = levelVu;
        channels_[1].currentLevelVu = levelVu;
        channels_[0].currentRmsDbfs = rmsDbfs;
        channels_[1].currentRmsDbfs = rmsDbfs;
    }

    // Process each channel in sub-blocks of kSubBlockSize samples
    for (int ch = 0; ch < activeChannels; ++ch)
    {
        float* const samples = channelData[ch];
        auto& chCtx = channels_[ch];
        int processedSamples = 0;

        while (processedSamples < numSamples)
        {
            const int subBlockLen = std::min(kSubBlockSize, numSamples - processedSamples);

            // Level tracking (if not linked)
            if (!stereoLinked_ || activeChannels < 2)
            {
                float env = chCtx.envelopeState;
                for (int i = 0; i < subBlockLen; ++i)
                {
                    const float x = samples[processedSamples + i] * driveGain;
                    env = (1.0f - alpha) * (x * x) + alpha * env;
                    if (env < 1.0e-30f) env = 0.0f;
                }
                chCtx.envelopeState = env;

                const float vRms = std::sqrt(env);
                const float rmsDbfs = (vRms > 1.0e-6f) ? 20.0f * std::log10(vRms) : -120.0f;
                chCtx.currentLevelVu = rmsDbfs - nominal0vuRmsDbfs_;
                chCtx.currentRmsDbfs = rmsDbfs;
            }

            const float levelVu = chCtx.currentLevelVu;

            if (mode_ == Saturation3dMode::MinimumPhaseFir)
            {
                // Interpolate target FIR taps for current sub-block level and channel
                interpolateTargetTaps(ch, levelVu, chCtx.targetTaps);

                // Compute per-sample linear ramp step
                const float invLen = 1.0f / static_cast<float>(subBlockLen);
                for (int n = 0; n < kFirTaps; ++n)
                {
                    chCtx.tapStep[n] = (chCtx.targetTaps[n] - chCtx.currentTaps[n]) * invLen;
                }

                // Process samples with continuous tap ramping and direct circular convolution
                int wp = chCtx.writePos;
                float* const hist = chCtx.history.data();
                float* const curTaps = chCtx.currentTaps.data();
                const float* const stepTaps = chCtx.tapStep.data();

                for (int i = 0; i < subBlockLen; ++i)
                {
                    for (int n = 0; n < kFirTaps; ++n)
                    {
                        curTaps[n] += stepTaps[n];
                    }

                    const float inSample = samples[processedSamples + i];
                    hist[wp] = inSample;

                    float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
#if defined(__clang__)
                    #pragma clang loop unroll_count(4)
#endif
                    for (int n = 0; n < kFirTaps; n += 4)
                    {
                        s0 += curTaps[n + 0] * hist[(wp - (n + 0)) & kBufferMask];
                        s1 += curTaps[n + 1] * hist[(wp - (n + 1)) & kBufferMask];
                        s2 += curTaps[n + 2] * hist[(wp - (n + 2)) & kBufferMask];
                        s3 += curTaps[n + 3] * hist[(wp - (n + 3)) & kBufferMask];
                    }

                    wp = (wp + 1) & kBufferMask;
                    samples[processedSamples + i] = sanitizeFloat((s0 + s1) + (s2 + s3));
                }
                chCtx.writePos = wp;
            }
            else // ParametricFilterBank mode
            {
                updateParametricTargetCoeffs(levelVu, chCtx.biquadTargetCoeffs);

                const float invLen = 1.0f / static_cast<float>(subBlockLen);
                for (int b = 0; b < ChannelContext::kNumBands; ++b)
                {
                    chCtx.biquadStepCoeffs[b].b0 = (chCtx.biquadTargetCoeffs[b].b0 - chCtx.biquadCurrentCoeffs[b].b0) * invLen;
                    chCtx.biquadStepCoeffs[b].b1 = (chCtx.biquadTargetCoeffs[b].b1 - chCtx.biquadCurrentCoeffs[b].b1) * invLen;
                    chCtx.biquadStepCoeffs[b].b2 = (chCtx.biquadTargetCoeffs[b].b2 - chCtx.biquadCurrentCoeffs[b].b2) * invLen;
                    chCtx.biquadStepCoeffs[b].a1 = (chCtx.biquadTargetCoeffs[b].a1 - chCtx.biquadCurrentCoeffs[b].a1) * invLen;
                    chCtx.biquadStepCoeffs[b].a2 = (chCtx.biquadTargetCoeffs[b].a2 - chCtx.biquadCurrentCoeffs[b].a2) * invLen;
                }

                for (int i = 0; i < subBlockLen; ++i)
                {
                    float y = samples[processedSamples + i];

                    for (int b = 0; b < ChannelContext::kNumBands; ++b)
                    {
                        auto& c = chCtx.biquadCurrentCoeffs[b];
                        const auto& step = chCtx.biquadStepCoeffs[b];
                        c.b0 += step.b0; c.b1 += step.b1; c.b2 += step.b2;
                        c.a1 += step.a1; c.a2 += step.a2;

                        auto& state = chCtx.biquadStates[b];
                        const float out = c.b0 * y + state.s1;
                        state.s1 = sanitizeFloat(c.b1 * y - c.a1 * out + state.s2);
                        state.s2 = sanitizeFloat(c.b2 * y - c.a2 * out);
                        y = out;
                    }
                    samples[processedSamples + i] = y;
                }
            }

            processedSamples += subBlockLen;
        }
    }
}

void Saturation3dEngine::process(float* left, float* right, int numSamples) noexcept
{
    float* channelData[2] = { left, right };
    process(channelData, (right != nullptr ? 2 : 1), numSamples);
}

void Saturation3dEngine::process(float* channelData, int numSamples, int channelIndex) noexcept
{
    if (channelIndex < 0 || channelIndex >= numChannels_) channelIndex = 0;
    float* dataArray[kMaxChannels]{};
    dataArray[channelIndex] = channelData;
    process(dataArray + channelIndex, 1, numSamples);
}

float Saturation3dEngine::processSample(int channel, float sample) noexcept
{
    float s = sample;
    process(&s, 1, channel);
    return s;
}

// =============================================================================
// Metering & Diagnostics
// =============================================================================

float Saturation3dEngine::getCurrentLevelVu(int channel) const noexcept
{
    const int ch = std::clamp(channel, 0, numChannels_ - 1);
    return channels_[ch].currentLevelVu;
}

float Saturation3dEngine::getCurrentRmsDbfs(int channel) const noexcept
{
    const int ch = std::clamp(channel, 0, numChannels_ - 1);
    return channels_[ch].currentRmsDbfs;
}

float Saturation3dEngine::getCurrentEnvelope(int channel) const noexcept
{
    const int ch = std::clamp(channel, 0, numChannels_ - 1);
    return channels_[ch].envelopeState;
}

std::array<float, Saturation3dEngine::kFirTaps> Saturation3dEngine::getFirTapsForLevelIndex(int levelIndex, int channel) const noexcept
{
    const int ch = std::clamp(channel, 0, kMaxChannels - 1);
    const int idx = std::clamp(levelIndex, 0, kLutLevels - 1);
    return firTables_[ch][idx];
}

std::array<float, Saturation3dEngine::kFirTaps> Saturation3dEngine::getOverdriveFirTaps(int channel) const noexcept
{
    const int ch = std::clamp(channel, 0, kMaxChannels - 1);
    return firOverdriveAsymptotic_[ch];
}

// =============================================================================
// Analytical Evaluation Utilities
// =============================================================================

float Saturation3dEngine::evaluateDeltaDb(float frequencyHz, float levelVu) const noexcept
{
    if (!hasLut_ || gridFreqs_.empty())
    {
        return 0.0f;
    }

    if (frequencyHz <= 150.0f || levelVu <= kMinLevelVu)
    {
        return 0.0f;
    }

    // Find frequency column interpolation
    auto it = std::lower_bound(gridFreqs_.begin(), gridFreqs_.end(), frequencyHz);
    int col = static_cast<int>(it - gridFreqs_.begin());
    float colFrac = 0.0f;
    int col0 = 0, col1 = 0;
    if (col <= 0)
    {
        col0 = col1 = 0;
    }
    else if (col >= kLutFreqs)
    {
        col0 = col1 = kLutFreqs - 1;
    }
    else
    {
        col0 = col - 1;
        col1 = col;
        colFrac = (frequencyHz - gridFreqs_[col0]) / (gridFreqs_[col1] - gridFreqs_[col0]);
    }

    auto evalAtCol = [&](int c) -> float {
        if (levelVu <= kMinLevelVu) return 0.0f;
        if (levelVu <= kMaxLevelVu)
        {
            const float u = (levelVu - kMinLevelVu) * (static_cast<float>(kLutLevels - 1) / (kMaxLevelVu - kMinLevelVu));
            const int k = std::clamp(static_cast<int>(u), 0, kLutLevels - 2);
            const float t = u - static_cast<float>(k);
            const float v0 = deltaMatrix_[k * kLutFreqs + c];
            const float v1 = deltaMatrix_[(k + 1) * kLutFreqs + c];
            return (1.0f - t) * v0 + t * v1;
        }
        // Overdrive Soft Tanh continuation
        const float dL = levelVu - kMaxLevelVu;
        const float tau = kOverdriveKneeVu * std::tanh(dL / kOverdriveKneeVu);
        const float vMax = deltaMatrix_[63 * kLutFreqs + c];
        const float slope = regularizedSlopes_[c];
        return vMax + slope * tau;
    };

    float dVal = (1.0f - colFrac) * evalAtCol(col0) + colFrac * evalAtCol(col1);
    dVal *= computeLfWeight(frequencyHz);
    return dVal;
}

double Saturation3dEngine::getMagnitudeResponseDb(double frequencyHz, float levelVu) const noexcept
{
    const auto H = evaluateTransferFunction(frequencyHz, levelVu);
    return 20.0 * std::log10(std::max(std::abs(H), 1.0e-9));
}

std::complex<double> Saturation3dEngine::evaluateTransferFunction(double frequencyHz, float levelVu) const noexcept
{
    if (mode_ == Saturation3dMode::MinimumPhaseFir)
    {
        std::array<float, kFirTaps> taps{};
        interpolateTargetTaps(0, levelVu, taps);

        std::complex<double> H(0.0, 0.0);
        for (int n = 0; n < kFirTaps; ++n)
        {
            const double omega = 2.0 * std::numbers::pi * frequencyHz * static_cast<double>(n) / sampleRate_;
            H += std::complex<double>(taps[n], 0.0) * std::exp(std::complex<double>(0.0, -omega));
        }
        return H;
    }
    else
    {
        std::array<BiquadCoeffs, 6> coeffs{};
        updateParametricTargetCoeffs(levelVu, coeffs);

        std::complex<double> H(1.0, 0.0);
        const double omega = 2.0 * std::numbers::pi * frequencyHz / sampleRate_;
        const std::complex<double> z1 = std::exp(std::complex<double>(0.0, -omega));
        const std::complex<double> z2 = std::exp(std::complex<double>(0.0, -2.0 * omega));

        for (int b = 0; b < 6; ++b)
        {
            const auto& c = coeffs[b];
            const std::complex<double> num = static_cast<double>(c.b0) + static_cast<double>(c.b1) * z1 + static_cast<double>(c.b2) * z2;
            const std::complex<double> den = 1.0 + static_cast<double>(c.a1) * z1 + static_cast<double>(c.a2) * z2;
            H *= (num / den);
        }
        return H;
    }
}

} // namespace tapedb
