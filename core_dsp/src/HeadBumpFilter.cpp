#include <tapedb/HeadBumpFilter.hpp>

#include <cmath>
#include <numbers>
#include <algorithm>

namespace tapedb
{

HeadBumpFilter::HeadBumpFilter() noexcept
{
    reset();
    setPassthroughInternal();
}

void HeadBumpFilter::reset() noexcept
{
    for (auto& st : states_)
    {
        st.s1 = 0.0f;
        st.s2 = 0.0f;
    }
}

void HeadBumpFilter::resetChannel(int channel) noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        states_[channel].s1 = 0.0f;
        states_[channel].s2 = 0.0f;
    }
}

void HeadBumpFilter::prepare(double sampleRate) noexcept
{
    if (sampleRate > 0.0)
    {
        sampleRate_ = sampleRate;
    }
    recalculateCoefficients();
}

void HeadBumpFilter::configure(const HeadBumpSpec& spec, double sampleRate) noexcept
{
    hasBump_ = spec.hasBump;
    centerFrequencyHz_ = spec.centerFrequencyHz;
    gainDb_ = spec.gainDb;
    qFactor_ = spec.qFactor;
    if (sampleRate > 0.0)
    {
        sampleRate_ = sampleRate;
    }
    recalculateCoefficients();
}

void HeadBumpFilter::setParameters(float centerFrequencyHz, float gainDb, float qFactor, double sampleRate, bool hasBump) noexcept
{
    hasBump_ = hasBump;
    centerFrequencyHz_ = centerFrequencyHz;
    gainDb_ = gainDb;
    qFactor_ = qFactor;
    if (sampleRate > 0.0)
    {
        sampleRate_ = sampleRate;
    }
    recalculateCoefficients();
}

void HeadBumpFilter::setPassthrough(bool passthrough) noexcept
{
    if (passthrough)
    {
        setPassthroughInternal();
    }
    else
    {
        recalculateCoefficients();
    }
}

void HeadBumpFilter::process(float* channelData, int numSamples) noexcept
{
    processChannel(0, channelData, numSamples);
}

void HeadBumpFilter::process(float* left, float* right, int numSamples) noexcept
{
    processChannel(0, left, numSamples);
    processChannel(1, right, numSamples);
}

void HeadBumpFilter::process(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || numChannels <= 0)
    {
        return;
    }

    const int activeChannels = std::min(numChannels, kMaxChannels);
    for (int ch = 0; ch < activeChannels; ++ch)
    {
        processChannel(ch, channelData[ch], numSamples);
    }
}

void HeadBumpFilter::processChannel(int channel, float* channelData, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || channel < 0 || channel >= kMaxChannels)
    {
        return;
    }

    if (isPassthrough_)
    {
        // When in passthrough with decayed state, audio buffer is untouched (transparent 0-cost passthrough)
        if (states_[channel].s1 == 0.0f && states_[channel].s2 == 0.0f)
        {
            return;
        }
    }

    const float b0 = static_cast<float>(coeffs_.b0);
    const float b1 = static_cast<float>(coeffs_.b1);
    const float b2 = static_cast<float>(coeffs_.b2);
    const float a1 = static_cast<float>(coeffs_.a1);
    const float a2 = static_cast<float>(coeffs_.a2);

    float s1 = states_[channel].s1;
    float s2 = states_[channel].s2;

    // Transposed Direct Form II difference equation loop:
    // y[n] = b0 * x[n] + s1[n-1]
    // s1[n] = b1 * x[n] - a1 * y[n] + s2[n-1]
    // s2[n] = b2 * x[n] - a2 * y[n]
    for (int i = 0; i < numSamples; ++i)
    {
        const float x = channelData[i];
        const float y = b0 * x + s1;
        s1 = b1 * x - a1 * y + s2;
        s2 = b2 * x - a2 * y;
        channelData[i] = y;
    }

    states_[channel].s1 = sanitizeState(s1);
    states_[channel].s2 = sanitizeState(s2);
}

float HeadBumpFilter::processSample(int channel, float inputSample) noexcept
{
    if (channel < 0 || channel >= kMaxChannels)
    {
        return inputSample;
    }

    if (isPassthrough_ && states_[channel].s1 == 0.0f && states_[channel].s2 == 0.0f)
    {
        return inputSample;
    }

    const float b0 = static_cast<float>(coeffs_.b0);
    const float b1 = static_cast<float>(coeffs_.b1);
    const float b2 = static_cast<float>(coeffs_.b2);
    const float a1 = static_cast<float>(coeffs_.a1);
    const float a2 = static_cast<float>(coeffs_.a2);

    const float x = inputSample;
    const float y = b0 * x + states_[channel].s1;
    states_[channel].s1 = b1 * x - a1 * y + states_[channel].s2;
    states_[channel].s2 = b2 * x - a2 * y;

    states_[channel].s1 = sanitizeState(states_[channel].s1);
    states_[channel].s2 = sanitizeState(states_[channel].s2);

    return y;
}

HeadBumpFilter::ChannelState HeadBumpFilter::getState(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return states_[channel];
    }
    return {};
}

std::complex<double> HeadBumpFilter::evaluateTransferFunction(double frequencyHz) const noexcept
{
    if (sampleRate_ <= 0.0 || frequencyHz < 0.0)
    {
        return { 1.0, 0.0 };
    }
    if (isPassthrough_)
    {
        return { 1.0, 0.0 };
    }

    const double omega = (2.0 * std::numbers::pi * frequencyHz) / sampleRate_;
    const std::complex<double> z1 = std::polar(1.0, -omega);
    const std::complex<double> z2 = std::polar(1.0, -2.0 * omega);

    const std::complex<double> num = coeffs_.b0 +
                                     coeffs_.b1 * z1 +
                                     coeffs_.b2 * z2;
    const std::complex<double> den = 1.0 +
                                     coeffs_.a1 * z1 +
                                     coeffs_.a2 * z2;

    if (std::abs(den) < 1.0e-15)
    {
        return { 0.0, 0.0 };
    }

    return num / den;
}

double HeadBumpFilter::getMagnitudeResponseDb(double frequencyHz) const noexcept
{
    const auto H = evaluateTransferFunction(frequencyHz);
    const double mag = std::abs(H);
    return (mag > 1.0e-15) ? (20.0 * std::log10(mag)) : -300.0;
}

void HeadBumpFilter::setPassthroughInternal() noexcept
{
    coeffs_.b0 = 1.0;
    coeffs_.b1 = 0.0;
    coeffs_.b2 = 0.0;
    coeffs_.a1 = 0.0;
    coeffs_.a2 = 0.0;
    isPassthrough_ = true;
}

void HeadBumpFilter::recalculateCoefficients() noexcept
{
    // Passthrough checks: when hasBump == false or gain_db == 0 or parameters are physically degenerate
    if (!hasBump_ || std::abs(gainDb_) < 1.0e-5f || sampleRate_ <= 0.0 ||
        centerFrequencyHz_ <= 0.0f || centerFrequencyHz_ >= static_cast<float>(sampleRate_ * 0.499) ||
        qFactor_ <= 0.0001f)
    {
        setPassthroughInternal();
        return;
    }

    // Robert Bristow-Johnson Audio EQ Cookbook Peaking Biquad Filter:
    // Intermediate calculation in high-precision double to prevent low-frequency numerical cancellation
    const double A = std::pow(10.0, static_cast<double>(gainDb_) / 40.0);
    const double omega0 = (2.0 * std::numbers::pi * static_cast<double>(centerFrequencyHz_)) / sampleRate_;
    const double cosOmega0 = std::cos(omega0);
    const double sinOmega0 = std::sin(omega0);
    const double alpha = sinOmega0 / (2.0 * static_cast<double>(qFactor_));

    const double b0 = 1.0 + alpha * A;
    const double b1 = -2.0 * cosOmega0;
    const double b2 = 1.0 - alpha * A;
    const double a0 = 1.0 + alpha / A;
    const double a1 = -2.0 * cosOmega0;
    const double a2 = 1.0 - alpha / A;

    // Safety guard against degenerate denominator
    if (std::abs(a0) < 1.0e-12)
    {
        setPassthroughInternal();
        return;
    }

    // Normalize by a0: B0 = b0/a0, B1 = b1/a0, B2 = b2/a0, A1 = a1/a0, A2 = a2/a0
    const double invA0 = 1.0 / a0;
    coeffs_.b0 = b0 * invA0;
    coeffs_.b1 = b1 * invA0;
    coeffs_.b2 = b2 * invA0;
    coeffs_.a1 = a1 * invA0;
    coeffs_.a2 = a2 * invA0;
    isPassthrough_ = false;
}

} // namespace tapedb
