#include <tapedb/LinearMasterFir.hpp>

#include <cmath>
#include <algorithm>
#include <numbers>

namespace tapedb
{

namespace
{

void radix2Fft(std::vector<std::complex<float>>& a, bool invert) noexcept
{
    const size_t n = a.size();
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

void synthesizeMinPhaseFir2048(const float* freqs, const float* magDbIn, int nFreqs,
                              double sampleRate, float* outTaps)
{
    constexpr size_t N_FFT = 16384;
    constexpr size_t N_SPEC = N_FFT / 2 + 1; // 8193

    std::vector<float> magDb(N_SPEC);
    const float freqNyquist = static_cast<float>(sampleRate * 0.5);

    // Linear interpolation of magnitude response onto uniform FFT bin grid
    for (size_t m = 0; m < N_SPEC; ++m)
    {
        const float f = static_cast<float>(m) * freqNyquist / static_cast<float>(N_SPEC - 1);

        auto it = std::lower_bound(freqs, freqs + nFreqs, f);
        int idx = static_cast<int>(it - freqs);
        float dVal = 0.0f;
        if (idx <= 0)
        {
            dVal = magDbIn[0];
        }
        else if (idx >= nFreqs)
        {
            dVal = magDbIn[nFreqs - 1];
        }
        else
        {
            float f0 = freqs[idx - 1];
            float f1 = freqs[idx];
            float frac = (f1 > f0) ? (f - f0) / (f1 - f0) : 0.0f;
            dVal = (1.0f - frac) * magDbIn[idx - 1] + frac * magDbIn[idx];
        }

        magDb[m] = std::clamp(dVal, -80.0f, 25.0f);
    }

    // Build symmetric log-magnitude spectrum
    std::vector<std::complex<float>> logSpec(N_FFT);
    for (size_t m = 0; m < N_SPEC; ++m)
    {
        float magLin = std::pow(10.0f, magDb[m] * 0.05f);
        logSpec[m] = std::complex<float>(std::log(std::max(magLin, 1.0e-5f)), 0.0f);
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

    // Minimum-phase complex frequency spectrum via FFT
    radix2Fft(minCep, false);

    for (size_t m = 0; m < N_FFT; ++m)
    {
        minCep[m] = std::exp(minCep[m]);
    }

    // Minimum-phase impulse response via IFFT
    radix2Fft(minCep, true);

    // Truncate to 2048 taps and apply smooth Hann window taper on final 128 taps
    constexpr int kNumTaps = LinearMasterFir::kFirTaps;
    constexpr int taperLen = 128;
    const int taperStart = kNumTaps - taperLen;

    for (int n = 0; n < kNumTaps; ++n)
    {
        float w = 1.0f;
        if (n >= taperStart)
        {
            const float phase = static_cast<float>(n - taperStart) / static_cast<float>(taperLen);
            w = 0.5f * (1.0f + std::cos(static_cast<float>(std::numbers::pi) * phase));
        }
        outTaps[n] = minCep[n].real() * w;
    }
}

} // namespace

LinearMasterFir::LinearMasterFir()
{
    prepare(48000.0, 512, 2);
}

void LinearMasterFir::prepare(double sampleRate, int maxBlockSize, int numChannels)
{
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 48000.0;
    maxBlockSize_ = std::max(1, maxBlockSize);
    numChannels_ = std::clamp(numChannels, 1, kMaxChannels);

    juce::dsp::ProcessSpec spec{sampleRate_, static_cast<juce::uint32>(maxBlockSize_), 1u};
    for (auto& convolver : measuredConvolvers_)
        convolver.prepare(spec);

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        history_[ch].fill(0.0f);
        writePos_[ch] = 0;
        if (!isLoaded_)
        {
            taps_[ch].fill(0.0f);
            taps_[ch][0] = 1.0f; // Default transparent unit impulse
        }
    }

    prepared_ = true;
}

void LinearMasterFir::reset() noexcept
{
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        history_[ch].fill(0.0f);
        writePos_[ch] = 0;
        measuredConvolvers_[static_cast<size_t>(ch)].reset();
    }
}

void LinearMasterFir::loadTaps(int channel, const float* taps, int numTaps)
{
    const int ch = std::clamp(channel, 0, kMaxChannels - 1);
    const int count = std::min(numTaps, kFirTaps);

    taps_[ch].fill(0.0f);
    if (taps != nullptr && count > 0)
    {
        std::copy(taps, taps + count, taps_[ch].begin());
    }
    else
    {
        taps_[ch][0] = 1.0f;
    }
    finalizeTaps();
    isLoaded_ = true;
    useMeasuredIr_ = false;
    measuredLatency_ = 0;
    measuredAlignmentDelay_ = 0;
}

void LinearMasterFir::setFlattestChannelMode(bool flattest) noexcept
{
    if (useFlattestChannel_ == flattest)
        return;

    useFlattestChannel_ = flattest;
    useMeasuredIr_ = !flattest && hasMeasuredIr_;
    if (!hasFlattestTaps_)
        return;

    const auto& src = flattest ? tapsFlattest_ : tapsAsymmetric_;
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        std::copy(src[ch].begin(), src[ch].end(), taps_[ch].begin());
    }
}

void LinearMasterFir::loadFromPackage(const TapeDbPackage& package, bool useFlattestChannel)
{
    useFlattestChannel_ = useFlattestChannel;
    hasFlattestTaps_ = false;
    hasMeasuredIr_ = false;
    useMeasuredIr_ = false;
    measuredLatency_ = 0;
    measuredAlignmentDelay_ = 0;
    measuredIrSizes_.fill(0);

    auto loadMeasuredIr = [&](const std::vector<float>& left, const std::vector<float>& right) {
        const auto& irL = left.empty() ? right : left;
        const auto& irR = right.empty() ? left : right;
        if (irL.empty())
            return;

        for (int ch = 0; ch < kMaxChannels; ++ch)
        {
            const auto& ir = (ch == 0) ? irL : irR;
            const auto peakIt = std::max_element(ir.begin(), ir.end(), [](float a, float b) { return std::abs(a) < std::abs(b); });
            const int peakIndex = static_cast<int>(std::distance(ir.begin(), peakIt));
            measuredAlignmentDelay_ = std::max(measuredAlignmentDelay_,
                static_cast<int>(std::lround(static_cast<double>(peakIndex) * sampleRate_ / package.getProfile().operatingSampleRateHz)));
            std::complex<double> response1k{0.0, 0.0};
            const double omega1k = 2.0 * std::numbers::pi * 1000.0 / package.getProfile().operatingSampleRateHz;
            for (size_t n = 0; n < ir.size(); ++n)
                response1k += static_cast<double>(ir[n]) * std::exp(std::complex<double>(0.0, -omega1k * static_cast<double>(n)));
            const float referenceGain = std::max(static_cast<float>(std::abs(response1k)), 1.0e-9f);
            juce::AudioBuffer<float> buffer(1, static_cast<int>(ir.size()));
            for (size_t n = 0; n < ir.size(); ++n)
                buffer.setSample(0, static_cast<int>(n), ir[n] / referenceGain);
            auto& convolver = measuredConvolvers_[static_cast<size_t>(ch)];
            convolver.loadImpulseResponse(std::move(buffer), package.getProfile().operatingSampleRateHz,
                                          juce::dsp::Convolution::Stereo::no,
                                          juce::dsp::Convolution::Trim::no,
                                          juce::dsp::Convolution::Normalise::no);
            convolver.prepare(juce::dsp::ProcessSpec{sampleRate_, static_cast<juce::uint32>(maxBlockSize_), 1u});
            measuredIrSizes_[static_cast<size_t>(ch)] = convolver.getCurrentIRSize();
            measuredLatency_ = std::max(measuredLatency_, convolver.getLatency());
        }
        hasMeasuredIr_ = true;
        useMeasuredIr_ = !useFlattestChannel_;
    };

    if (package.hasLinearResponse())
    {
        const auto& lin = package.getLinearResponse();
        if (!lin.freqs.empty() && !lin.magnitudeDbL.empty())
        {
            const auto& magR = lin.magnitudeDbR.empty() ? lin.magnitudeDbL : lin.magnitudeDbR;

            // 1. Asymmetric measured stereo response
            synthesizeMinPhaseFir2048(lin.freqs.data(), lin.magnitudeDbL.data(),
                                      static_cast<int>(lin.freqs.size()), sampleRate_,
                                      tapsAsymmetric_[0].data());
            synthesizeMinPhaseFir2048(lin.freqs.data(), magR.data(),
                                      static_cast<int>(lin.freqs.size()), sampleRate_,
                                      tapsAsymmetric_[1].data());
            finalizeTapsArray(tapsAsymmetric_);

            // 2. Flattest-channel symmetric response (channel with lower ripple)
            const bool leftIsFlatter = (lin.rippleDbL <= lin.rippleDbR);
            const auto& bestMag = leftIsFlatter ? lin.magnitudeDbL : magR;
            synthesizeMinPhaseFir2048(lin.freqs.data(), bestMag.data(),
                                      static_cast<int>(lin.freqs.size()), sampleRate_,
                                      tapsFlattest_[0].data());
            std::copy(tapsFlattest_[0].begin(), tapsFlattest_[0].end(), tapsFlattest_[1].begin());
            finalizeTapsArray(tapsFlattest_);
            hasFlattestTaps_ = true;

            // 3. Activate selected tap set
            const auto& active = useFlattestChannel ? tapsFlattest_ : tapsAsymmetric_;
            for (int ch = 0; ch < kMaxChannels; ++ch)
            {
                std::copy(active[ch].begin(), active[ch].end(), taps_[ch].begin());
            }
            if (lin.irLinearConsistentL && lin.irLinearConsistentR)
                loadMeasuredIr(lin.irLinearL, lin.irLinearR);
            isLoaded_ = true;
            return;
        }
    }

    if (package.hasGroundTruthCurves())
    {
        const auto& gt = package.getGroundTruthCurves();
        if (!gt.frequencies.empty() && !gt.steps.empty())
        {
            // Find reference step closest to -2 VU
            const GroundTruthFanStep* refStep = &gt.steps[0];
            float bestDist = 1e9f;
            for (const auto& s : gt.steps)
            {
                float dist = std::abs(s.levelVu - (-2.0f));
                if (dist < bestDist)
                {
                    bestDist = dist;
                    refStep = &s;
                }
            }

            const auto& magL = !refStep->magLeftNorm.empty() ? refStep->magLeftNorm : refStep->magStereoNorm;
            const auto& magR = !refStep->magRightNorm.empty() ? refStep->magRightNorm : refStep->magStereoNorm;
            const auto& symMag = !refStep->magStereoNorm.empty() ? refStep->magStereoNorm : magL;

            if (!magL.empty())
            {
                // Asymmetric
                synthesizeMinPhaseFir2048(gt.frequencies.data(), magL.data(),
                                          static_cast<int>(gt.frequencies.size()), sampleRate_,
                                          tapsAsymmetric_[0].data());
                synthesizeMinPhaseFir2048(gt.frequencies.data(), magR.data(),
                                          static_cast<int>(gt.frequencies.size()), sampleRate_,
                                          tapsAsymmetric_[1].data());
                finalizeTapsArray(tapsAsymmetric_);

                // Symmetrical
                synthesizeMinPhaseFir2048(gt.frequencies.data(), symMag.data(),
                                          static_cast<int>(gt.frequencies.size()), sampleRate_,
                                          tapsFlattest_[0].data());
                std::copy(tapsFlattest_[0].begin(), tapsFlattest_[0].end(), tapsFlattest_[1].begin());
                finalizeTapsArray(tapsFlattest_);
                hasFlattestTaps_ = true;

                const auto& active = useFlattestChannel ? tapsFlattest_ : tapsAsymmetric_;
                for (int ch = 0; ch < kMaxChannels; ++ch)
                {
                    std::copy(active[ch].begin(), active[ch].end(), taps_[ch].begin());
                }
                const auto& irL = refStep->irLeft.empty() ? refStep->irStereo : refStep->irLeft;
                const auto& irR = refStep->irRight.empty() ? refStep->irStereo : refStep->irRight;
                loadMeasuredIr(irL, irR);
                isLoaded_ = true;
                return;
            }
        }
    }

    // Fallback: load wallace FIR taps if available
    const auto& wallace = package.getWallaceFirTaps();
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        tapsAsymmetric_[ch].fill(0.0f);
        tapsFlattest_[ch].fill(0.0f);
        if (!wallace.empty())
        {
            const int count = std::min(static_cast<int>(wallace.size()), kFirTaps);
            std::copy(wallace.begin(), wallace.begin() + count, tapsAsymmetric_[ch].begin());
            std::copy(wallace.begin(), wallace.begin() + count, tapsFlattest_[ch].begin());
        }
        else
        {
            tapsAsymmetric_[ch][0] = 1.0f;
            tapsFlattest_[ch][0] = 1.0f;
        }
    }
    finalizeTapsArray(tapsAsymmetric_);
    finalizeTapsArray(tapsFlattest_);
    hasFlattestTaps_ = true;

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        std::copy(tapsAsymmetric_[ch].begin(), tapsAsymmetric_[ch].end(), taps_[ch].begin());
    }
    isLoaded_ = true;
}

void LinearMasterFir::synthesizeFromResponse(const std::vector<float>& freqs,
                                             const std::vector<float>& magL,
                                             const std::vector<float>& magR)
{
    synthesizeMinPhaseFir2048(freqs.data(), magL.data(), static_cast<int>(freqs.size()),
                              sampleRate_, taps_[0].data());

    synthesizeMinPhaseFir2048(freqs.data(), magR.data(), static_cast<int>(freqs.size()),
                              sampleRate_, taps_[1].data());

    finalizeTaps();
    isLoaded_ = true;
}

void LinearMasterFir::process(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || !prepared_)
    {
        return;
    }

    const int activeChannels = std::min(numChannels, numChannels_);
    for (int ch = 0; ch < activeChannels; ++ch)
    {
        float* const samples = channelData[ch];
        if (samples == nullptr) continue;

        if (useMeasuredIr_)
        {
            float* channelPointers[] = {samples};
            juce::dsp::AudioBlock<float> block(channelPointers, 1u, static_cast<size_t>(numSamples));
            juce::dsp::ProcessContextReplacing<float> context(block);
            measuredConvolvers_[static_cast<size_t>(ch)].process(context);
            continue;
        }

        for (int i = 0; i < numSamples; ++i)
        {
            samples[i] = processSample(ch, samples[i]);
        }
    }
}

void LinearMasterFir::process(float* channelData, int numSamples, int channelIndex) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || !prepared_)
    {
        return;
    }

    const int ch = std::clamp(channelIndex, 0, numChannels_ - 1);
    if (useMeasuredIr_)
    {
        float* channelPointers[] = {channelData};
        juce::dsp::AudioBlock<float> block(channelPointers, 1u, static_cast<size_t>(numSamples));
        juce::dsp::ProcessContextReplacing<float> context(block);
        measuredConvolvers_[static_cast<size_t>(ch)].process(context);
        return;
    }
    for (int i = 0; i < numSamples; ++i)
    {
        channelData[i] = processSample(ch, channelData[i]);
    }
}

std::vector<float> LinearMasterFir::getTapsVector(int channel) const
{
    const int ch = std::clamp(channel, 0, kMaxChannels - 1);
    return std::vector<float>(taps_[ch].begin(), taps_[ch].end());
}

} // namespace tapedb
