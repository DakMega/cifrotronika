#include <tapedb/AzimuthAllpass.hpp>

#include <cmath>
#include <numbers>
#include <algorithm>

namespace tapedb
{

AzimuthAllpass::AzimuthAllpass() noexcept
{
    reset();
    isBypassed_ = true;
}

void AzimuthAllpass::reset() noexcept
{
    for (auto& ch : channels_)
    {
        ch.delayBuffer.fill(0.0f);
        ch.writeIndex = 0;
        ch.x1 = 0.0f;
        ch.y1 = 0.0f;
    }
}

void AzimuthAllpass::prepare(double sampleRate) noexcept
{
    if (sampleRate > 0.0)
    {
        sampleRate_ = sampleRate;
    }
    reset();
    updateDelays();
}

void AzimuthAllpass::configure(const TapeDbPackage& package, double sampleRate) noexcept
{
    azimuthDelayUs_ = package.getAzimuthDelayUs();
    prepare(sampleRate);
}

void AzimuthAllpass::setAzimuthDelayUs(float azimuthDelayUs) noexcept
{
    azimuthDelayUs_ = std::isfinite(azimuthDelayUs) ? azimuthDelayUs : 0.0f;
    updateDelays();
}

void AzimuthAllpass::updateDelays() noexcept
{
    if (std::abs(azimuthDelayUs_) < 1.0e-7f || sampleRate_ <= 0.0)
    {
        isBypassed_ = true;
        deltaSamples_ = 0.0f;
        baseDelaySamples_ = 0;
        for (auto& ch : channels_)
        {
            ch.intDelay = 0;
            ch.fracDelay = 0.0f;
            ch.aCoeff = 0.0f;
            ch.useAllpass = false;
        }
        return;
    }

    isBypassed_ = false;
    const double tauSec = static_cast<double>(azimuthDelayUs_) * 1.0e-6;
    const double delta = tauSec * sampleRate_;
    deltaSamples_ = static_cast<float>(delta);

    // Symmetric split: Left gets -delta/2, Right gets +delta/2
    // Interchannel delay: Delay_R - Delay_L = (+delta/2) - (-delta/2) = +delta
    const double halfDelta = delta * 0.5;
    const double rawL = -halfDelta;
    const double rawR = +halfDelta;

    // Minimum raw delay may be negative; add common integer base delay to guarantee causality (>= 0)
    const double minRaw = std::min(rawL, rawR);
    if (minRaw < 0.0)
    {
        baseDelaySamples_ = static_cast<int>(std::ceil(-minRaw));
    }
    else
    {
        baseDelaySamples_ = 0;
    }

    const double dL = rawL + static_cast<double>(baseDelaySamples_);
    const double dR = rawR + static_cast<double>(baseDelaySamples_);

    const double delays[2] = { dL, dR };
    constexpr double kTargetFreqHz = 10000.0;
    const double w0 = (2.0 * std::numbers::pi * kTargetFreqHz) / sampleRate_;

    for (int ch = 0; ch < 2; ++ch)
    {
        double d = delays[ch];
        if (d < 0.0)
        {
            d = 0.0;
        }

        int intPart = static_cast<int>(std::floor(d));
        double fracPart = d - static_cast<double>(intPart);

        if (fracPart > 0.999999)
        {
            intPart += 1;
            fracPart = 0.0;
        }
        else if (fracPart < 1.0e-6)
        {
            fracPart = 0.0;
        }

        channels_[ch].intDelay = intPart & kBufferMask;
        channels_[ch].fracDelay = static_cast<float>(fracPart);

        if (fracPart > 0.0)
        {
            // Frequency-prewarped allpass tuning at 10 kHz (f0 = 10000 Hz)
            // Ensures exact interchannel phase delay matching at 10 kHz across all sample rates
            // while preserving strictly flat unit magnitude |H(f)| == 1.0 (0.0000 dB ripple).
            // Formula: g = tan(d * w0 / 2) / tan(w0 / 2), a = (1 - g) / (1 + g)
            if (w0 < std::numbers::pi * 0.999)
            {
                const double tanHalfW0 = std::tan(0.5 * w0);
                const double tanFracHalfW0 = std::tan(0.5 * fracPart * w0);
                if (std::abs(tanHalfW0) > 1e-12)
                {
                    const double g = tanFracHalfW0 / tanHalfW0;
                    channels_[ch].aCoeff = static_cast<float>((1.0 - g) / (1.0 + g));
                }
                else
                {
                    channels_[ch].aCoeff = static_cast<float>((1.0 - fracPart) / (1.0 + fracPart));
                }
            }
            else
            {
                channels_[ch].aCoeff = static_cast<float>((1.0 - fracPart) / (1.0 + fracPart));
            }
            channels_[ch].useAllpass = true;
        }
        else
        {
            channels_[ch].aCoeff = 0.0f;
            channels_[ch].useAllpass = false;
        }
    }

    // Surround / auxiliary channels (2..7) receive common baseDelay with no fractional shift
    for (int ch = 2; ch < kMaxChannels; ++ch)
    {
        channels_[ch].intDelay = baseDelaySamples_ & kBufferMask;
        channels_[ch].fracDelay = 0.0f;
        channels_[ch].aCoeff = 0.0f;
        channels_[ch].useAllpass = false;
    }
}

float AzimuthAllpass::processSample(int channel, float sample) noexcept
{
    if (channel < 0 || channel >= kMaxChannels)
    {
        return sample;
    }
    if (isBypassed_)
    {
        return sample;
    }

    auto& ch = channels_[channel];
    const float in = sanitizeFloat(sample);

    // 1. Integer delay line
    ch.delayBuffer[ch.writeIndex] = in;
    const int readIndex = (ch.writeIndex - ch.intDelay) & kBufferMask;
    const float delayedSample = ch.delayBuffer[readIndex];
    ch.writeIndex = (ch.writeIndex + 1) & kBufferMask;

    // 2. Fractional delay allpass
    if (!ch.useAllpass)
    {
        ch.x1 = delayedSample;
        ch.y1 = delayedSample;
        return delayedSample;
    }

    // Difference equation: y[n] = a * (x[n] - y[n-1]) + x[n-1]
    const float a = ch.aCoeff;
    const float out = a * (delayedSample - ch.y1) + ch.x1;
    ch.x1 = delayedSample;
    ch.y1 = sanitizeFloat(out);
    return out;
}

void AzimuthAllpass::processChannel(int channel, float* channelData, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || channel < 0 || channel >= kMaxChannels)
    {
        return;
    }
    if (isBypassed_)
    {
        return;
    }

    auto& ch = channels_[channel];
    const int intDel = ch.intDelay;
    const bool useAp = ch.useAllpass;
    const float a = ch.aCoeff;
    float x1 = ch.x1;
    float y1 = ch.y1;
    int wIdx = ch.writeIndex;
    auto& buf = ch.delayBuffer;

    for (int i = 0; i < numSamples; ++i)
    {
        const float in = sanitizeFloat(channelData[i]);
        buf[wIdx] = in;
        const int rIdx = (wIdx - intDel) & kBufferMask;
        const float dSample = buf[rIdx];
        wIdx = (wIdx + 1) & kBufferMask;

        if (!useAp)
        {
            channelData[i] = dSample;
            x1 = dSample;
            y1 = dSample;
        }
        else
        {
            const float out = a * (dSample - y1) + x1;
            x1 = dSample;
            y1 = sanitizeFloat(out);
            channelData[i] = out;
        }
    }

    ch.writeIndex = wIdx;
    ch.x1 = x1;
    ch.y1 = y1;
}

void AzimuthAllpass::process(float* left, float* right, int numSamples, bool enabled) noexcept
{
    float* channelPointers[2] = { left, right };
    process(channelPointers, (right != nullptr) ? 2 : 1, numSamples, enabled);
}

void AzimuthAllpass::process(float* const* channelData, int numChannels, int numSamples, bool enabled) noexcept
{
    if (channelData == nullptr || numChannels <= 0 || numSamples <= 0 || isBypassed_)
    {
        return;
    }

    const int activeChannels = std::min(numChannels, kMaxChannels);

    if (enabled)
    {
        for (int ch = 0; ch < activeChannels; ++ch)
        {
            processChannel(ch, channelData[ch], numSamples);
        }
    }
    else
    {
        // Aligned bypass: both channels receive identical baseDelaySamples_ with NO fractional phase rotation.
        // This eliminates interchannel azimuth skew while preserving sample alignment in fixed-latency mode.
        if (baseDelaySamples_ == 0)
        {
            return;
        }

        const int intDel = baseDelaySamples_ & kBufferMask;
        for (int ch = 0; ch < activeChannels; ++ch)
        {
            float* data = channelData[ch];
            if (data == nullptr) continue;
            auto& c = channels_[ch];
            int wIdx = c.writeIndex;
            auto& buf = c.delayBuffer;

            for (int i = 0; i < numSamples; ++i)
            {
                const float in = sanitizeFloat(data[i]);
                buf[wIdx] = in;
                const int rIdx = (wIdx - intDel) & kBufferMask;
                data[i] = buf[rIdx];
                wIdx = (wIdx + 1) & kBufferMask;
            }

            c.writeIndex = wIdx;
            c.x1 = 0.0f;
            c.y1 = 0.0f;
        }
    }
}

float AzimuthAllpass::getChannelDelaySamples(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return static_cast<float>(channels_[channel].intDelay) + channels_[channel].fracDelay;
    }
    return 0.0f;
}

int AzimuthAllpass::getChannelIntegerDelay(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return channels_[channel].intDelay;
    }
    return 0;
}

float AzimuthAllpass::getChannelFractionalDelay(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return channels_[channel].fracDelay;
    }
    return 0.0f;
}

float AzimuthAllpass::getChannelAllpassCoeff(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return channels_[channel].aCoeff;
    }
    return 0.0f;
}

bool AzimuthAllpass::isChannelAllpassActive(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return channels_[channel].useAllpass;
    }
    return false;
}

std::complex<double> AzimuthAllpass::evaluateTransferFunction(int channel, double frequencyHz) const noexcept
{
    if (channel < 0 || channel >= kMaxChannels || sampleRate_ <= 0.0 || frequencyHz < 0.0)
    {
        return { 1.0, 0.0 };
    }
    if (isBypassed_)
    {
        return { 1.0, 0.0 };
    }

    const auto& ch = channels_[channel];
    const double omega = (2.0 * std::numbers::pi * frequencyHz) / sampleRate_;

    // Integer delay transfer function: z^-M = exp(-j * omega * M)
    const std::complex<double> H_int = std::polar(1.0, -omega * static_cast<double>(ch.intDelay));

    if (!ch.useAllpass)
    {
        return H_int;
    }

    // 1st-order Allpass: A(z) = (a + z^-1) / (1 + a * z^-1)
    const double a = static_cast<double>(ch.aCoeff);
    const std::complex<double> z1 = std::polar(1.0, -omega);
    const std::complex<double> num = a + z1;
    const std::complex<double> den = 1.0 + a * z1;

    return H_int * (num / den);
}

double AzimuthAllpass::getMagnitudeResponseDb(int channel, double frequencyHz) const noexcept
{
    const auto H = evaluateTransferFunction(channel, frequencyHz);
    const double mag = std::abs(H);
    return (mag > 1.0e-15) ? (20.0 * std::log10(mag)) : -300.0;
}

double AzimuthAllpass::getPhaseResponseRad(int channel, double frequencyHz) const noexcept
{
    const auto H = evaluateTransferFunction(channel, frequencyHz);
    return std::arg(H);
}

double AzimuthAllpass::getPhaseDifferenceDeg(double frequencyHz) const noexcept
{
    const double phaseL = getPhaseResponseRad(0, frequencyHz);
    const double phaseR = getPhaseResponseRad(1, frequencyHz);
    double diffRad = phaseR - phaseL;

    while (diffRad > std::numbers::pi)
    {
        diffRad -= 2.0 * std::numbers::pi;
    }
    while (diffRad < -std::numbers::pi)
    {
        diffRad += 2.0 * std::numbers::pi;
    }

    return diffRad * (180.0 / std::numbers::pi);
}

} // namespace tapedb
