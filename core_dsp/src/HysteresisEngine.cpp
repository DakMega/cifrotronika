#include <tapedb/HysteresisEngine.hpp>

#include <cmath>
#include <algorithm>

namespace tapedb
{

HysteresisEngine::HysteresisEngine() noexcept
{
    // Windowed-sinc halfband lowpass at 1/4 of the internal (2x) rate.
    // Linear phase, unity DC gain; interpolation gain of 2 compensated by the
    // zero-stuffing energy (filter DC gain = 2 for the upsampled stream).
    constexpr int M = kHalfbandTaps - 1;
    double sum = 0.0;
    for (int n = 0; n < kHalfbandTaps; ++n)
    {
        const double c = static_cast<double>(n) - M / 2.0;
        const double sinc = (std::abs(c) < 1.0e-9) ? 1.0 : std::sin(3.14159265358979 * c / 2.0) / (3.14159265358979 * c / 2.0);
        const double win = 0.54 - 0.46 * std::cos(2.0 * 3.14159265358979 * static_cast<double>(n) / static_cast<double>(M));
        hbCoeffs_[static_cast<size_t>(n)] = static_cast<float>(sinc * win);
        sum += hbCoeffs_[static_cast<size_t>(n)];
    }
    // Normalize DC gain to 2 (zero-stuffing loses half the energy)
    const float g = static_cast<float>(2.0 / sum);
    for (auto& c : hbCoeffs_)
        c *= g;
    reset();
}

void HysteresisEngine::reset() noexcept
{
    mState_.fill(0.0f);
    hPrev_.fill(0.0f);
    dcX1_.fill(0.0f);
    dcY1_.fill(0.0f);
    for (auto& os : osState_)
    {
        os.up.fill(0.0f);
        os.down.fill(0.0f);
        os.upIdx = 0;
        os.downIdx = 0;
    }
}

void HysteresisEngine::resetChannel(int channel) noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        mState_[static_cast<size_t>(channel)] = 0.0f;
        hPrev_[static_cast<size_t>(channel)] = 0.0f;
        dcX1_[static_cast<size_t>(channel)] = 0.0f;
        dcY1_[static_cast<size_t>(channel)] = 0.0f;
        osState_[static_cast<size_t>(channel)].up.fill(0.0f);
        osState_[static_cast<size_t>(channel)].down.fill(0.0f);
        osState_[static_cast<size_t>(channel)].upIdx = 0;
        osState_[static_cast<size_t>(channel)].downIdx = 0;
    }
}

void HysteresisEngine::prepare(double sampleRate, int /*maxBlockSize*/, int /*numChannels*/) noexcept
{
    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 96000.0;
    dcPole_ = static_cast<float>(std::exp(-2.0 * 3.14159265358979 * 5.0 / sampleRate_));
    reset();
}

void HysteresisEngine::configure(const TapeDbPackage& package, double sampleRate) noexcept
{
    configure(package.getHysteresis(), package.getCalibration(), sampleRate);
}

void HysteresisEngine::configure(const HysteresisSpec& spec, const CalibrationLevels& calib, double sampleRate) noexcept
{
    const bool prevMasterMode = masterMode_;
    masterMode_ = false;

    sampleRate_ = (sampleRate > 0.0) ? sampleRate : 96000.0;
    dcPole_ = static_cast<float>(std::exp(-2.0 * 3.14159265358979 * 5.0 / sampleRate_));
    frequencyBank_.clear();
    normalizedState_ = false;
    frequencyLower_.fill(0);
    frequencyUpper_.fill(0);
    frequencyMix_.fill(0.0f);
    activeFrequency_.fill(spec.selectedFrequencyHz > 0.0f ? spec.selectedFrequencyHz : spec.testFrequencyHz);

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        const size_t idx = static_cast<size_t>(ch);
        const bool useRight = (ch % 2 == 1) && spec.hasRightChannel;
        hMin_[idx] = useRight ? spec.inputHRangeAmR[0] : spec.inputHRangeAm[0];
        hMax_[idx] = useRight ? spec.inputHRangeAmR[1] : spec.inputHRangeAm[1];
        mMin_[idx] = useRight ? spec.stateMRangeAmR[0] : spec.stateMRangeAm[0];
        mMax_[idx] = useRight ? spec.stateMRangeAmR[1] : spec.stateMRangeAm[1];
        lutPos_[idx] = useRight ? spec.lutPosR.data() : spec.lutPos.data();
        lutNeg_[idx] = useRight ? spec.lutNegR.data() : spec.lutNeg.data();

        const float hSpan = std::max(1.0f, hMax_[idx] - hMin_[idx]);
        const float mSpan = std::max(1.0f, mMax_[idx] - mMin_[idx]);
        invHRange_[idx] = 1.0f / hSpan;
        invMRange_[idx] = 1.0f / mSpan;
        dhStep_[idx] = hSpan / static_cast<float>(kGridSize - 1);

        calibrateDriveToMol(spec, calib, ch);

        const float fNom = (spec.testFrequencyHz > 1.0f) ? spec.testFrequencyHz : 315.0f;
        chi0_[idx] = measureNominalChi(calib, fNom, ch);
        const float ms = useRight ? spec.msAmR : spec.msAm;
        const float a = useRight ? spec.aAmR : spec.aAm;
        if (!(chi0_[idx] > 1.0e-6f))
            chi0_[idx] = std::max(1.0e-6f, ms / (3.0f * std::max(1.0f, a)));

        outNorm_[idx] = 1.0f / std::max(1.0e-12f, drive_[idx] * chi0_[idx]);
        normGainInv_[idx] = outNorm_[idx];
    }

    buildFrequencyBank(spec, calib);
    masterMode_ = prevMasterMode;
    isConfigured_ = true;
    reset();
}

void HysteresisEngine::compileStateSpaceLuts(const HysteresisFrequencyModel& model, bool right,
                                             std::vector<float>& positive, std::vector<float>& negative) noexcept
{
    constexpr int grid = kGridSize;
    const float ms = right ? model.msAmR : model.msAmL;
    const float a = std::max(1.0e-6f, right ? model.aAmR : model.aAmL);
    const float k = right ? model.kAmR : model.kAmL;
    const float c = right ? model.cReversibleR : model.cReversibleL;
    const float alpha = right ? model.alphaCouplingR : model.alphaCouplingL;
    const float hStep = 120000.0f / static_cast<float>(grid - 1);
    positive.resize(static_cast<size_t>(grid * grid));
    negative.resize(static_cast<size_t>(grid * grid));

    auto langevin = [](double x) {
        x = std::clamp(x, -50.0, 50.0);
        if (std::abs(x) <= 1.0e-4)
            return x * (1.0 / 3.0 - x * x * (1.0 / 45.0 - x * x * (2.0 / 945.0)));
        return 1.0 / std::tanh(x) - 1.0 / x;
    };
    auto derivative = [](double x) {
        x = std::clamp(x, -50.0, 50.0);
        if (std::abs(x) <= 1.0e-4)
            return 1.0 / 3.0 - x * x * (1.0 / 15.0 - x * x * (2.0 / 189.0));
        const double coth = 1.0 / std::tanh(x);
        return 1.0 - coth * coth + 1.0 / (x * x);
    };

    for (int i = 0; i < grid; ++i)
    {
        const double h = -60000.0 + static_cast<double>(i) * hStep;
        for (int j = 0; j < grid; ++j)
        {
            const double m = -static_cast<double>(ms) + static_cast<double>(j) * (2.0 * ms / (grid - 1));
            const double x = (h + alpha * m) / a;
            const double man = ms * langevin(x);
            const double diff = man - m;
            const double g = (c / a) * ms * derivative(x);
            const double total = std::abs(1.0 - alpha * g) < 1.0e-9 ? 1.0e-9 : 1.0 - alpha * g;
            const double denomPos = (1.0 - c) * k - alpha * diff;
            const double denomNeg = -(1.0 - c) * k - alpha * diff;
            const double safePos = std::abs(denomPos) < 1.0e-9 ? 1.0e-9 : denomPos;
            const double safeNeg = std::abs(denomNeg) < 1.0e-9 ? 1.0e-9 : denomNeg;
            const double fPos = diff > 0.0 ? (1.0 - c) * diff / safePos : 0.0;
            const double fNeg = diff < 0.0 ? (1.0 - c) * diff / safeNeg : 0.0;
            const double dPos = std::clamp((fPos + g) / total, -50.0, 500.0);
            const double dNeg = std::clamp((fNeg + g) / total, -50.0, 500.0);
            const size_t index = static_cast<size_t>(i * grid + j);
            positive[index] = static_cast<float>(std::clamp(m + dPos * hStep, -static_cast<double>(ms), static_cast<double>(ms)));
            negative[index] = static_cast<float>(std::clamp(m - dNeg * hStep, -static_cast<double>(ms), static_cast<double>(ms)));
        }
    }
}

float HysteresisEngine::interpolateBankTable(const BankChannel& bank, const float* table,
                                             float h, float m) const noexcept
{
    if (table == nullptr)
        return 0.0f;

    const float u = std::clamp((h - bank.hMin) * bank.invHRange * 511.0f, 0.0f, 510.999f);
    const float v = std::clamp((m - bank.mMin) * bank.invMRange * 511.0f, 0.0f, 510.999f);
    const int i0 = static_cast<int>(u);
    const int i1 = i0 + 1;
    const int j0 = static_cast<int>(v);
    const int j1 = j0 + 1;
    const float fu = u - static_cast<float>(i0);
    const float fv = v - static_cast<float>(j0);
    const int row0 = i0 * kGridSize;
    const int row1 = i1 * kGridSize;

    return (1.0f - fu) * (1.0f - fv) * table[row0 + j0] +
           fu * (1.0f - fv) * table[row1 + j0] +
           (1.0f - fu) * fv * table[row0 + j1] +
           fu * fv * table[row1 + j1];
}

float HysteresisEngine::interpolateFrequencySlope(bool ascending, float h, float m,
                                                  int channel) const noexcept
{
    const size_t idx = static_cast<size_t>(configIndex(channel));
    const size_t lower = frequencyLower_[idx];
    const size_t upper = frequencyUpper_[idx];
    const float mix = frequencyMix_[idx];
    const BankChannel& a = frequencyBank_[lower].channels[idx];
    const BankChannel& b = frequencyBank_[upper].channels[idx];
    const float* tableA = ascending ? a.lutPos.data() : a.lutNeg.data();
    const float* tableB = ascending ? b.lutPos.data() : b.lutNeg.data();
    const float valueA = interpolateBankTable(a, tableA, h, m);
    const float slopeA = ascending ? (valueA - m) / a.dhStep : (m - valueA) / a.dhStep;
    if (lower == upper || mix <= 0.0f)
        return slopeA;
    if (mix >= 1.0f)
    {
        const float valueB = interpolateBankTable(b, tableB, h, m);
        return ascending ? (valueB - m) / b.dhStep : (m - valueB) / b.dhStep;
    }
    const float valueB = interpolateBankTable(b, tableB, h, m);
    const float slopeB = ascending ? (valueB - m) / b.dhStep : (m - valueB) / b.dhStep;
    return slopeA * (1.0f - mix) + slopeB * mix;
}

void HysteresisEngine::updateFrequencyConfig(int channel, size_t lower, size_t upper,
                                             float mix) noexcept
{
    const size_t idx = static_cast<size_t>(channel);
    const BankChannel& a = frequencyBank_[lower].channels[idx];
    const BankChannel& b = frequencyBank_[upper].channels[idx];
    frequencyLower_[idx] = lower;
    frequencyUpper_[idx] = upper;
    frequencyMix_[idx] = mix;
    hMin_[idx] = a.hMin * (1.0f - mix) + b.hMin * mix;
    hMax_[idx] = a.hMax * (1.0f - mix) + b.hMax * mix;
    msActive_[idx] = a.mMax * (1.0f - mix) + b.mMax * mix;
    mMin_[idx] = -msActive_[idx];
    mMax_[idx] = msActive_[idx];
    invHRange_[idx] = 1.0f / std::max(1.0f, hMax_[idx] - hMin_[idx]);
    invMRange_[idx] = 1.0f / std::max(1.0f, mMax_[idx] - mMin_[idx]);
    dhStep_[idx] = a.dhStep * (1.0f - mix) + b.dhStep * mix;
    drive_[idx] = a.drive * (1.0f - mix) + b.drive * mix;
    outNorm_[idx] = a.outNorm * (1.0f - mix) + b.outNorm * mix;
    chi0_[idx] = a.chi0 * (1.0f - mix) + b.chi0 * mix;
    normGainInv_[idx] = outNorm_[idx];
}

void HysteresisEngine::buildFrequencyBank(const HysteresisSpec& spec, const CalibrationLevels& calib) noexcept
{
    if (!spec.multiFrequencyAvailable || spec.frequencyModels.empty())
        return;

    frequencyBank_.reserve(spec.frequencyModels.size());
    for (const auto& model : spec.frequencyModels)
    {
        BankEntry entry;
        entry.frequencyHz = model.frequencyHz;
        for (int ch = 0; ch < 2; ++ch)
        {
            const size_t idx = static_cast<size_t>(ch);
            const bool right = ch == 1;
            hMin_[idx] = right ? spec.inputHRangeAmR[0] : spec.inputHRangeAm[0];
            hMax_[idx] = right ? spec.inputHRangeAmR[1] : spec.inputHRangeAm[1];
            const float ms = right ? model.msAmR : model.msAmL;
            mMin_[idx] = -ms; mMax_[idx] = ms;
            invHRange_[idx] = 1.0f / std::max(1.0f, hMax_[idx] - hMin_[idx]);
            invMRange_[idx] = 1.0f / std::max(1.0f, mMax_[idx] - mMin_[idx]);
            dhStep_[idx] = (hMax_[idx] - hMin_[idx]) / static_cast<float>(kGridSize - 1);
            auto& bank = entry.channels[idx];
            compileStateSpaceLuts(model, right, bank.lutPos, bank.lutNeg);
            lutPos_[idx] = bank.lutPos.data();
            lutNeg_[idx] = bank.lutNeg.data();

            HysteresisSpec blockSpec;
            blockSpec.testFrequencyHz = model.frequencyHz;
            blockSpec.mol3pctHeadroomVu = right ? model.mol3pctHeadroomVuR : model.mol3pctHeadroomVuL;
            calibrateDriveToMol(blockSpec, calib, ch);
            chi0_[idx] = measureNominalChi(calib, model.frequencyHz, ch);
            if (!(chi0_[idx] > 1.0e-6f))
                chi0_[idx] = std::max(1.0e-6f, ms / (3.0f * std::max(1.0f, right ? model.aAmR : model.aAmL)));
            outNorm_[idx] = 1.0f / std::max(1.0e-12f, drive_[idx] * chi0_[idx]);
            bank.hMin = hMin_[idx]; bank.hMax = hMax_[idx];
            bank.mMin = mMin_[idx]; bank.mMax = mMax_[idx];
            bank.invHRange = invHRange_[idx]; bank.invMRange = invMRange_[idx];
            bank.dhStep = dhStep_[idx];
            bank.drive = drive_[idx]; bank.outNorm = outNorm_[idx]; bank.chi0 = chi0_[idx];
        }
        frequencyBank_.push_back(std::move(entry));
    }
    std::sort(frequencyBank_.begin(), frequencyBank_.end(), [](const BankEntry& a, const BankEntry& b) {
        return a.frequencyHz < b.frequencyHz;
    });
    activeFrequency_.fill(-1.0f);
    selectFrequency(spec.selectedFrequencyHz, spec.selectedFrequencyHz);
    normalizedState_ = true;
}

void HysteresisEngine::selectFrequency(float leftHz, float rightHz) noexcept
{
    if (frequencyBank_.empty())
        return;

    auto select = [&](float frequency, int channel) {
        const size_t idx = static_cast<size_t>(channel);
        if (!(frequency > 0.0f))
            frequency = activeFrequency_[idx] > 0.0f ? activeFrequency_[idx] : frequencyBank_.front().frequencyHz;
        if (frequency <= frequencyBank_.front().frequencyHz)
        {
            updateFrequencyConfig(channel, 0, 0, 0.0f);
            activeFrequency_[idx] = frequencyBank_.front().frequencyHz;
            return;
        }
        if (frequency >= frequencyBank_.back().frequencyHz)
        {
            const size_t last = frequencyBank_.size() - 1;
            updateFrequencyConfig(channel, last, last, 0.0f);
            activeFrequency_[idx] = frequencyBank_.back().frequencyHz;
            return;
        }

        const auto upper = std::upper_bound(frequencyBank_.begin(), frequencyBank_.end(), frequency,
            [](float value, const BankEntry& entry) { return value < entry.frequencyHz; });
        const size_t upperIndex = static_cast<size_t>(upper - frequencyBank_.begin());
        const size_t lowerIndex = upperIndex - 1;
        const float lowerFrequency = frequencyBank_[lowerIndex].frequencyHz;
        const float upperFrequency = frequencyBank_[upperIndex].frequencyHz;
        const float mix = std::log(frequency / lowerFrequency) /
                          std::log(upperFrequency / lowerFrequency);
        updateFrequencyConfig(channel, lowerIndex, upperIndex, mix);
        activeFrequency_[idx] = frequency;
    };

    select(leftHz, 0);
    select(rightHz, 1);
}

void HysteresisEngine::setFundamental(float leftHz, float rightHz) noexcept
{
    selectFrequency(leftHz, rightHz);
}

float HysteresisEngine::getActiveFrequency(int channel) const noexcept
{
    return activeFrequency_[static_cast<size_t>(std::clamp(channel, 0, kMaxChannels - 1))];
}

float HysteresisEngine::interpolateTable(const float* table, float h, float m, int channel) const noexcept
{
    if (table == nullptr)
    {
        return 0.0f;
    }

    const size_t idx = static_cast<size_t>(configIndex(channel));
    const float u = std::clamp((h - hMin_[idx]) * invHRange_[idx] * 511.0f, 0.0f, 510.999f);
    const float v = std::clamp((m - mMin_[idx]) * invMRange_[idx] * 511.0f, 0.0f, 510.999f);

    const int i0 = static_cast<int>(u);
    const int i1 = i0 + 1;
    const int j0 = static_cast<int>(v);
    const int j1 = j0 + 1;

    const float fu = u - static_cast<float>(i0);
    const float fv = v - static_cast<float>(j0);

    const float w00 = (1.0f - fu) * (1.0f - fv);
    const float w10 = fu * (1.0f - fv);
    const float w01 = (1.0f - fu) * fv;
    const float w11 = fu * fv;

    const int row0 = i0 * kGridSize;
    const int row1 = i1 * kGridSize;

    return w00 * table[row0 + j0] +
           w10 * table[row1 + j0] +
           w01 * table[row0 + j1] +
           w11 * table[row1 + j1];
}

float HysteresisEngine::coreStep(int channel, float h, float& mState, float& hPrev) const noexcept
{
    const size_t idx = static_cast<size_t>(configIndex(channel));
    const float dH = h - hPrev;
    const float state = mState;
    const float stateScale = normalizedState_ ? std::max(1.0f, msActive_[idx]) : 1.0f;
    const float stateMin = normalizedState_ ? -1.0f : mMin_[idx];
    const float stateMax = normalizedState_ ? 1.0f : mMax_[idx];
    const bool hasTables = normalizedState_ ? !frequencyBank_.empty()
                                            : lutPos_[idx] != nullptr && lutNeg_[idx] != nullptr;
    float y;
    float mNew;

    if ((dH > kMidpointThreshold || dH < -kMidpointThreshold) && hasTables)
    {
        const bool ascending = (dH > 0.0f);
        const float* lut = ascending ? lutPos_[idx] : lutNeg_[idx];
        const int nSub = std::clamp(static_cast<int>(std::ceil(std::abs(dH) / (8.0f * dhStep_[idx]))), 1, 64);
        const float dHsub = dH / static_cast<float>(nSub);
        float mCur = state;
        float hCur = hPrev;
        double mSum = 0.0;
        for (int s = 0; s < nSub; ++s)
        {
            auto slope = [&](float hh, float stateValue) {
                if (normalizedState_)
                    return interpolateFrequencySlope(ascending, hh, stateValue * stateScale, channel);
                const float t = interpolateTable(lut, hh, stateValue, channel);
                return ascending ? (t - stateValue) / dhStep_[idx] : (stateValue - t) / dhStep_[idx];
            };
            const float hNext = hPrev + dH * static_cast<float>(s + 1) / static_cast<float>(nSub);
            const float hMid = 0.5f * (hCur + hNext);
            const float k1 = dHsub * slope(hCur, mCur) / stateScale;
            const float k2 = dHsub * slope(hMid, std::clamp(mCur + 0.5f * k1, stateMin, stateMax)) / stateScale;
            const float k3 = dHsub * slope(hMid, std::clamp(mCur + 0.5f * k2, stateMin, stateMax)) / stateScale;
            const float k4 = dHsub * slope(hNext, std::clamp(mCur + k3, stateMin, stateMax)) / stateScale;
            mCur = std::clamp(mCur + (k1 + 2.0f * k2 + 2.0f * k3 + k4) / 6.0f, stateMin, stateMax);
            hCur = hNext;
            mSum += mCur;
        }
        mNew = mCur;
        y = static_cast<float>(mSum / static_cast<double>(nSub)) * stateScale;
    }
    else
    {
        const float hMid = 0.5f * (h + hPrev);
        const float physicalM = state * stateScale;
        float sPos = 0.0f;
        float sNeg = 0.0f;
        if (normalizedState_)
        {
            sPos = interpolateFrequencySlope(true, hMid, physicalM, channel);
            sNeg = interpolateFrequencySlope(false, hMid, physicalM, channel);
        }
        else
        {
            if (lutPos_[idx] != nullptr)
                sPos = (interpolateTable(lutPos_[idx], hMid, physicalM, channel) - physicalM) / dhStep_[idx];
            if (lutNeg_[idx] != nullptr)
                sNeg = (physicalM - interpolateTable(lutNeg_[idx], hMid, physicalM, channel)) / dhStep_[idx];
        }
        const float inc = 0.5f * (sPos + sNeg) * dH / stateScale;
        mNew = state + inc;
        y = mNew * stateScale;
    }

    if (!std::isfinite(y) || !std::isfinite(mNew))
    {
        mState = 0.0f;
        hPrev = h;
        return 0.0f;
    }

    mState = std::clamp(mNew, stateMin, stateMax);
    hPrev = h;
    return normalizedState_ ? std::clamp(y, -stateScale, stateScale)
                            : std::clamp(y, mMin_[idx], mMax_[idx]);
}

void HysteresisEngine::calibrateDriveToMol(const HysteresisSpec& spec, const CalibrationLevels& calib, int channel) noexcept
{
    const size_t idx = static_cast<size_t>(channel);
    const bool useRight = (channel % 2 == 1) && spec.hasRightChannel;
    const float molVu = useRight ? spec.mol3pctHeadroomVuR : spec.mol3pctHeadroomVu;
    const float effMol = std::min(molVu, 12.0f);
    const float ampMol = std::pow(10.0f, (calib.nominal0vuRmsDbfs + effMol) / 20.0f) * 1.41421356f;
    const float fTest = (spec.testFrequencyHz > 1.0f) ? spec.testFrequencyHz : 315.0f;

    drive_[idx] = 1.0f;
    if (lutPos_[idx] == nullptr || lutNeg_[idx] == nullptr || ampMol <= 0.0f)
        return;

    const int cycleLen = std::max(16, static_cast<int>(std::lround(sampleRate_ / fTest)));
    const int warmCycles = 2;
    const int measCycles = 8;
    const int warmN = warmCycles * cycleLen;
    const int measN = measCycles * cycleLen;
    const float phaseStep = 2.0f * 3.14159265358979f / static_cast<float>(cycleLen);

    auto measureThd = [&](float drive) -> float
    {
        drive_[idx] = drive;
        float m = 0.0f;
        float hp = 0.0f;
        OsState os{};
        float phase = 0.0f;
        for (int i = 0; i < warmN; ++i)
        {
            (void)osStep(channel, ampMol * std::sin(phase), m, hp, os);
            phase += phaseStep;
        }
        // Goertzel at fundamental and odd harmonics (integer cycles -> exact bins)
        double gRe[4] = {0.0, 0.0, 0.0, 0.0};
        double gIm[4] = {0.0, 0.0, 0.0, 0.0};
        const float w[4] = {
            2.0f * std::cos(2.0f * 3.14159265358979f * static_cast<float>(measCycles) / static_cast<float>(measN)),
            2.0f * std::cos(2.0f * 3.14159265358979f * static_cast<float>(3 * measCycles) / static_cast<float>(measN)),
            2.0f * std::cos(2.0f * 3.14159265358979f * static_cast<float>(5 * measCycles) / static_cast<float>(measN)),
            2.0f * std::cos(2.0f * 3.14159265358979f * static_cast<float>(7 * measCycles) / static_cast<float>(measN))
        };
        phase = 0.0f;
        for (int i = 0; i < measN; ++i)
        {
            const float y = osStep(channel, ampMol * std::sin(phase), m, hp, os);
            for (int b = 0; b < 4; ++b)
            {
                const double tmp = gRe[b];
                gRe[b] = w[b] * gRe[b] - gIm[b] + y;
                gIm[b] = tmp;
            }
            phase += phaseStep;
        }
        double pFund = 0.0;
        double pHarm = 0.0;
        for (int b = 0; b < 4; ++b)
        {
            const double p = gRe[b] * gRe[b] + gIm[b] * gIm[b] - w[b] * gRe[b] * gIm[b];
            if (b == 0)
                pFund = p;
            else
                pHarm += std::max(0.0, p);
        }
        if (pFund <= 1.0e-12)
            return 0.0f;
        return static_cast<float>(std::sqrt(pHarm / pFund) * 100.0);
    };

    float lo = 0.02f * hMax_[idx] / ampMol;
    float hi = 3.0f * hMax_[idx] / ampMol;
    if (measureThd(hi) < 3.0f)
    {
        drive_[idx] = hi;
        return;
    }
    for (int it = 0; it < 32; ++it)
    {
        const float mid = std::sqrt(lo * hi);
        if (measureThd(mid) < 3.0f)
            lo = mid;
        else
            hi = mid;
    }
    drive_[idx] = hi;
}

float HysteresisEngine::measureNominalChi(const CalibrationLevels& calib, float fTest, int channel) const noexcept
{
    const size_t idx = static_cast<size_t>(channel);
    if (lutPos_[idx] == nullptr || lutNeg_[idx] == nullptr || drive_[idx] <= 0.0f)
        return 0.0f;

    const float xAmp = std::pow(10.0f, calib.nominal0vuRmsDbfs / 20.0f) * 1.41421356f;
    const float hAmp = xAmp * drive_[idx];
    const int cycleLen = std::max(16, static_cast<int>(std::lround(sampleRate_ / fTest)));
    const float phaseStep = 2.0f * 3.14159265358979f / static_cast<float>(cycleLen);
    const int measN = 8 * cycleLen;
    const float w = 2.0f * std::cos(2.0f * 3.14159265358979f * 8.0f / static_cast<float>(measN));

    float m = 0.0f;
    float hp = 0.0f;
    OsState os{};
    float phase = 0.0f;
    for (int i = 0; i < 4 * cycleLen; ++i)
    {
        (void)osStep(channel, xAmp * std::sin(phase), m, hp, os);
        phase += phaseStep;
    }
    double gRe = 0.0;
    double gIm = 0.0f;
    phase = 0.0f;
    for (int i = 0; i < measN; ++i)
    {
        const float y = osStep(channel, xAmp * std::sin(phase), m, hp, os);
        const double tmp = gRe;
        gRe = w * gRe - gIm + y;
        gIm = tmp;
        phase += phaseStep;
    }
    const double p = gRe * gRe + gIm * gIm - w * gRe * gIm;
    // Goertzel amplitude = 2*sqrt(p)/N for a real sinusoid
    const double mAmp = 2.0 * std::sqrt(std::max(0.0, p)) / static_cast<double>(measN);
    return static_cast<float>(mAmp / std::max(1.0e-9f, hAmp));
}

float HysteresisEngine::processSample(int channel, float inputSample) noexcept
{
    if (bypass_ || !isConfigured_)
    {
        return inputSample;
    }

    const size_t ch = static_cast<size_t>(std::clamp(channel, 0, kMaxChannels - 1));

    // Record-chain AC coupling (~5 Hz): the magnetic state integrates the field,
    // so any DC / subsonic offset would walk M into saturation (flux walking).
    // Real record amplifiers are AC-coupled; model that here.
    const float xAc = inputSample - dcX1_[ch] + dcPole_ * dcY1_[ch];
    dcX1_[ch] = inputSample;
    dcY1_[ch] = flushDenormal(xAc);

    const float clampedInput = std::clamp(xAc, -4.0f, 4.0f);
    const size_t cfg = static_cast<size_t>(configIndex(channel));
    const float h = std::clamp(clampedInput * drive_[cfg], hMin_[cfg], hMax_[cfg]);

    const float m = coreStep(channel, h, mState_[ch], hPrev_[ch]);

    return flushDenormal(m * outNorm_[cfg]);
}

void HysteresisEngine::processChannel(int channel, float* channelData, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0)
    {
        return;
    }

    if (bypass_ || !isConfigured_)
    {
        return;
    }

    const size_t ch = static_cast<size_t>(std::clamp(channel, 0, kMaxChannels - 1));
    const size_t cfg = static_cast<size_t>(configIndex(channel));

    for (int i = 0; i < numSamples; ++i)
    {
        const float x = std::isfinite(channelData[i]) ? channelData[i] : 0.0f;

        // Record-chain AC coupling at host rate
        const float xAc = flushDenormal(x - dcX1_[ch] + dcPole_ * dcY1_[ch]);
        dcX1_[ch] = x;
        dcY1_[ch] = xAc;

        float y = osStep(channel, xAc, mState_[ch], hPrev_[ch], osState_[ch]);
        if (!std::isfinite(y))
        {
            y = 0.0f;
            mState_[ch] = 0.0f;
            hPrev_[ch] = 0.0f;
        }
        channelData[i] = flushDenormal(y * outNorm_[cfg]);
    }
}

float HysteresisEngine::osStep(int channel, float xAc, float& m, float& hp, OsState& os) const noexcept
{
    const size_t idx = static_cast<size_t>(configIndex(channel));
    // 2x upsample (polyphase halfband), ring-buffer history (no per-sample shifts)
    constexpr int upN = kHalfbandTaps;          // 33
    constexpr int downN = kHalfbandTaps + 16;   // 49
    auto& up = os.up;
    auto& down = os.down;
    up[static_cast<size_t>(os.upIdx)] = xAc;
    // Halfband property: even-indexed coefficients are zero except the center
    // (h[16]), so phase 0 is a single multiply; phase 1 has 16 nonzero taps.
    int rC = os.upIdx - 8;
    if (rC < 0) rC += upN;
    const float u0 = hbCoeffs_[16] * up[static_cast<size_t>(rC)];
    float u1 = 0.0f;
    for (int k = 0; k <= 15; ++k)
    {
        int r = os.upIdx - k;
        if (r < 0) r += upN;
        u1 += hbCoeffs_[static_cast<size_t>(2 * k + 1)] * up[static_cast<size_t>(r)];
    }
    os.upIdx = (os.upIdx + 1 == upN) ? 0 : os.upIdx + 1;

    // Nonlinear magnetic core at 2x rate
    const float h0 = std::clamp(std::clamp(u0, -4.0f, 4.0f) * drive_[idx], hMin_[idx], hMax_[idx]);
    const float h1 = std::clamp(std::clamp(u1, -4.0f, 4.0f) * drive_[idx], hMin_[idx], hMax_[idx]);
    const float m0 = coreStep(channel, h0, m, hp);
    const float m1 = coreStep(channel, h1, m, hp);

    // 2x downsample (halfband decimation, 8 host samples group delay)
    const int d1 = os.downIdx;
    int d0 = d1 - 1;
    if (d0 < 0) d0 += downN;
    down[static_cast<size_t>(d1)] = m1;
    down[static_cast<size_t>(d0)] = m0;
    // Decimation: even coefficients vanish except center j=16.
    // Anchor at d0 - 32 (m0 at 16 host samples prior = n - 24) so the total
    // 2x upsample (8) + downsample (16) group delay equals kLatencyHostSamples (24).
    int rC2 = d0 - 32;
    if (rC2 < 0) rC2 += downN;
    float y = hbCoeffs_[16] * down[static_cast<size_t>(rC2)];
    for (int j = 1; j < kHalfbandTaps; j += 2)
    {
        int r = d0 - 16 - j;
        if (r < 0) r += downN;
        y += hbCoeffs_[static_cast<size_t>(j)] * down[static_cast<size_t>(r)];
    }
    y *= 0.5f;
    os.downIdx = (os.downIdx + 2 >= downN) ? os.downIdx + 2 - downN : os.downIdx + 2;
    return y;
}

void HysteresisEngine::process(float* left, float* right, int numSamples) noexcept
{
    if (numSamples <= 0 || (bypass_ || !isConfigured_))
    {
        return;
    }

    if (left != nullptr)
    {
        processChannel(0, left, numSamples);
    }
    if (right != nullptr)
    {
        processChannel(1, right, numSamples);
    }
}

void HysteresisEngine::process(float* const* channelData, int numChannels, int numSamples) noexcept
{
    if (channelData == nullptr || numSamples <= 0 || (bypass_ || !isConfigured_))
    {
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

float HysteresisEngine::getStateM(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        const size_t idx = static_cast<size_t>(channel);
        return normalizedState_ ? mState_[idx] * msActive_[idx] : mState_[idx];
    }
    return 0.0f;
}

float HysteresisEngine::getPrevH(int channel) const noexcept
{
    if (channel >= 0 && channel < kMaxChannels)
    {
        return hPrev_[static_cast<size_t>(channel)];
    }
    return 0.0f;
}

} // namespace tapedb