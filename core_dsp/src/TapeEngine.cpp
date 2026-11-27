#include <tapedb/TapeEngine.hpp>

#include <cmath>
#include <algorithm>

namespace tapedb
{

TapeEngine::TapeEngine()
{
    prepare(ProcessConfig{48000.0, 512, 2});
}

TapeEngine::~TapeEngine() = default;

void TapeEngine::prepare(const ProcessConfig& config)
{
    sampleRate_ = (config.sampleRate > 0.0) ? config.sampleRate : 48000.0;
    maxBlockSize_ = std::max(1, config.maxBlockSize);
    numChannels_ = std::clamp(config.numChannels, 1, kMaxChannels);

    // Pre-allocate scratch buffers strictly in prepare (zero heap allocations in process)
    cleanTapL_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
    cleanTapR_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
    thdMeterSatL_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
    thdMeterSatR_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
    bypassTapL_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);
    bypassTapR_.assign(static_cast<size_t>(maxBlockSize_), 0.0f);

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        constexpr size_t initialCapacity = 8192;
        dryDelayCapacity_[static_cast<size_t>(ch)] = initialCapacity;
        dryDelayMask_[static_cast<size_t>(ch)] = initialCapacity - 1;
        dryDelayBuffers_[static_cast<size_t>(ch)].assign(initialCapacity, 0.0f);
        dryDelayWritePos_[static_cast<size_t>(ch)] = 0;
    }

    thdAlignCapacity_ = 4096;
    thdAlignMask_ = thdAlignCapacity_ - 1;
    for (int ch = 0; ch < kMaxChannels; ++ch)
        thdAlignDelayBuffers_[static_cast<size_t>(ch)].assign(thdAlignCapacity_, 0.0f);
    thdAlignWritePos_.fill(0);
    thdAcDcPole_ = static_cast<float>(std::exp(-2.0 * std::numbers::pi * 5.0 / sampleRate_));

    // Prepare all subsystems
    linearMasterFir_.prepare(sampleRate_, maxBlockSize_, numChannels_);
    phaseResponseFir_.prepare(sampleRate_, maxBlockSize_, numChannels_);
    headBumpFilter_.prepare(sampleRate_);
    headBumpFilterR_.prepare(sampleRate_);
    wallaceFilter_.prepare(sampleRate_, maxBlockSize_, numChannels_);
    saturation3dEngine_.prepare(sampleRate_, maxBlockSize_, numChannels_);
    hysteresisEngine_.prepare(sampleRate_, maxBlockSize_, numChannels_);
    wowFlutterEngine_.prepare(sampleRate_, maxBlockSize_, numChannels_);
    noiseGenerator_.prepare(sampleRate_, maxBlockSize_, numChannels_);
    azimuthFilter_.prepare(sampleRate_);
    thdEstimator_.prepare(sampleRate_);
    volterraEngine_.prepare(sampleRate_, maxBlockSize_);
    dispersionFilter_.prepare(sampleRate_);
    slewRateLimiter_.prepare(sampleRate_);

    // Ballistics coefficient (~50 ms smoothing for quasi-RMS telemetry)
    rmsAlpha_ = static_cast<float>(std::exp(-1.0 / (sampleRate_ * 0.050)));

    reset();
    prepared_ = true;
}

void TapeEngine::reset()
{
    prevInGain_.fill(1.0f);
    prevOutGain_.fill(1.0f);
    smoothedInRmsL_ = 0.0f;
    smoothedInRmsR_ = 0.0f;
    smoothedOutRmsL_ = 0.0f;
    smoothedOutRmsR_ = 0.0f;
    smoothedInVuL_ = 0.0f;
    smoothedInVuR_ = 0.0f;
    smoothedOutVuL_ = 0.0f;
    smoothedOutVuR_ = 0.0f;
    vuVelInL_ = 0.0f;
    vuVelInR_ = 0.0f;
    vuVelOutL_ = 0.0f;
    vuVelOutR_ = 0.0f;

    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        std::fill(dryDelayBuffers_[static_cast<size_t>(ch)].begin(), dryDelayBuffers_[static_cast<size_t>(ch)].end(), 0.0f);
        dryDelayWritePos_[static_cast<size_t>(ch)] = 0;
        std::fill(thdAlignDelayBuffers_[static_cast<size_t>(ch)].begin(), thdAlignDelayBuffers_[static_cast<size_t>(ch)].end(), 0.0f);
    }
    thdAlignWritePos_.fill(0);
    thdAcDcX1_.fill(0.0f);
    thdAcDcY1_.fill(0.0f);
    prevThdNonlinearDelay_ = -1;
    prevThdAcEnabled_ = false;

    linearMasterFir_.reset();
    subBassHpFilter_.reset();
    headBumpFilter_.reset();
    headBumpFilterR_.reset();
    wallaceFilter_.reset();
    saturation3dEngine_.reset();
    hysteresisEngine_.reset();
    wowFlutterEngine_.reset();
    noiseGenerator_.reset();
    azimuthFilter_.reset();
    thdEstimator_.reset();
    volterraEngine_.reset();
    dispersionFilter_.reset();
    slewRateLimiter_.reset();

    telemetry_ = TelemetryData{};
}

void TapeEngine::loadPreset(const TapeDbPackage& package, bool useFlattestChannel)
{
    requestedFlattestLinear_ = useFlattestChannel;
    const HeadBumpSpec passthroughHeadBump{false, 0.0f, 0.0f, 1.0f, {}, {}};
    if (package.hasLinearResponse() || package.hasGroundTruthCurves())
    {
        linearMasterFir_.loadFromPackage(package, useFlattestChannel);
        subBassHpFilter_.configure(0.0f, sampleRate_);
        headBumpFilter_.configure(passthroughHeadBump, sampleRate_);
        headBumpFilterR_.configure(passthroughHeadBump, sampleRate_);
        wallaceFilter_.loadTaps({1.0f}, sampleRate_);
    }
    else if (package.hasWallace())
    {
        linearMasterFir_.loadTaps(0, nullptr, 0);
        linearMasterFir_.loadTaps(1, nullptr, 0);
        subBassHpFilter_.configure(20.0f, sampleRate_);
        headBumpFilter_.configure(package.getHeadBump(), sampleRate_);
        headBumpFilterR_.configure(package.getHeadBumpR(), sampleRate_);
        wallaceFilter_.loadFromPackage(package);
    }
    else
    {
        linearMasterFir_.loadTaps(0, nullptr, 0);
        linearMasterFir_.loadTaps(1, nullptr, 0);
        subBassHpFilter_.configure(0.0f, sampleRate_);
        headBumpFilter_.configure(passthroughHeadBump, sampleRate_);
        headBumpFilterR_.configure(passthroughHeadBump, sampleRate_);
        wallaceFilter_.loadTaps({1.0f}, sampleRate_);
    }

    if (package.hasSaturation3d())
    {
        saturation3dEngine_.loadFromPackage(package);
        saturation3dEngine_.setBypass(false);
    }
    else
        saturation3dEngine_.setBypass(true);

    if (package.hasHysteresis())
    {
        hysteresisEngine_.loadFromPackage(package);
        hysteresisEngine_.setBypass(false);
    }
    else
        hysteresisEngine_.setBypass(true);

    volterraEngine_.loadFromPackage(package);
    phaseResponseFir_.loadFromPackage(package);
    if (package.hasWowFlutter())
    {
        wowFlutterEngine_.loadFromPackage(package);
        wowFlutterEngine_.setBypass(false);
    }
    else
        wowFlutterEngine_.setBypass(true);

    if (package.hasNoise())
    {
        noiseGenerator_.loadFromPackage(package);
        if (package.getNoise().captureValid)
        {
            noiseGenerator_.setHissEnabled(true);
            noiseGenerator_.setElectronicsEnabled(true);
        }
    }
    else
    {
        noiseGenerator_.setHissEnabled(false);
        noiseGenerator_.setElectronicsEnabled(false);
    }
    azimuthFilter_.configure(package, sampleRate_);

    const float cutL = package.getEffectiveCutoffHzL();
    const float cutR = package.getEffectiveCutoffHzR();
    const float nom0vu = package.getCalibration().nominal0vuRmsDbfs;
    const float molHeadroom = package.getHysteresis().mol3pctHeadroomVu;

    dispersionHeadBump_ = package.getHeadBump();
    dispersionCutoffL_ = cutL;
    dispersionCutoffR_ = cutR;
    if (linearMasterFir_.isUsingMeasuredIr())
        dispersionFilter_.configure(HeadBumpSpec{}, -1.0f, -1.0f, sampleRate_);
    else
        dispersionFilter_.configure(package.getHeadBump(), cutL, cutR, sampleRate_);
    slewRateLimiter_.configure(cutL, cutR, nom0vu, molHeadroom, package.getHysteresis().molCalibrated, sampleRate_);

    nominal0vuRmsDbfs_ = package.getCalibration().nominal0vuRmsDbfs;
    const float effectiveMolVu = (package.getHysteresis().molCalibrated && std::isfinite(molHeadroom))
        ? std::clamp(molHeadroom, 0.5f, 24.0f)
        : 6.0f;
    const float molPeakLinear = std::pow(10.0f, (nominal0vuRmsDbfs_ + effectiveMolVu) / 20.0f) * 1.41421356f;
    // Algebraic soft-knee curve y = v / (1 + v^4)^(1/4) hits exact 3.00% THD at v = 0.8254.
    thdMolDriveScale_ = 0.8254f / std::max(1.0e-5f, molPeakLinear);

    recalculateFixedLatency();
    ensureDryDelayCapacity();

    reset();
    presetLoaded_ = true;
}

void TapeEngine::setFlattestChannelLinear(bool enabled) noexcept
{
    requestedFlattestLinear_ = enabled;
    const bool effectiveFlattest = enabled || configuredMasterMode_;
    linearMasterFir_.setFlattestChannelMode(effectiveFlattest);
    phaseResponseFir_.setFlattestChannelMode(effectiveFlattest);
    if (effectiveFlattest)
        dispersionFilter_.configure(dispersionHeadBump_, dispersionCutoffL_, dispersionCutoffR_, sampleRate_);
    else
        dispersionFilter_.configure(HeadBumpSpec{}, -1.0f, -1.0f, sampleRate_);
    recalculateFixedLatency();
    ensureDryDelayCapacity();
}

void TapeEngine::setPreciseSimulation(bool enabled) noexcept
{
    if (preciseSimulation_ == enabled)
        return;
    preciseSimulation_ = enabled;
    recalculateFixedLatency();
    ensureDryDelayCapacity();
}

void TapeEngine::configureLatency(bool fixedLatency, bool wowFlutterEnabled, bool azimuthEnabled, bool bypass,
                                  bool masterMode) noexcept
{
    configuredFixedLatency_ = fixedLatency;
    configuredWowFlutterEnabled_ = wowFlutterEnabled;
    configuredAzimuthEnabled_ = azimuthEnabled;
    configuredMasterMode_ = masterMode;
    configuredBypass_ = bypass;
    const bool effectiveFlattest = requestedFlattestLinear_ || configuredMasterMode_;
    linearMasterFir_.setFlattestChannelMode(effectiveFlattest);
    phaseResponseFir_.setFlattestChannelMode(effectiveFlattest);
    recalculateFixedLatency();
    ensureDryDelayCapacity();
}

void TapeEngine::ensureDryDelayCapacity() noexcept
{
    const size_t required = static_cast<size_t>(std::max(1, fixedLatencyTotal_ + maxBlockSize_ + 1));
    size_t capacity = 8192;
    while (capacity < required)
        capacity <<= 1U;
    for (int ch = 0; ch < kMaxChannels; ++ch)
    {
        const size_t index = static_cast<size_t>(ch);
        if (dryDelayCapacity_[index] < capacity)
        {
            dryDelayCapacity_[index] = capacity;
            dryDelayMask_[index] = capacity - 1;
            dryDelayBuffers_[index].assign(capacity, 0.0f);
            dryDelayWritePos_[index] = 0;
        }
    }
}

void TapeEngine::recalculateFixedLatency() noexcept
{
    const int linearLatency = linearMasterFir_.getLatencySamples();
    const int volterraLatency = volterraEngine_.isConfigured() ? volterraEngine_.getLatencySamples() : 0;
    const int hysteresisLatency = hysteresisEngine_.isConfigured() && !hysteresisEngine_.isBypassed()
        ? HysteresisEngine::getLatencySamples() : 0;
    // Volterra and hysteresis are alternative nonlinear paths. Compensate the
    // larger active branch, never their sum.
    const int nonlinearLatency = std::max(volterraLatency, hysteresisLatency);
    const int wowFlutterLatency = wowFlutterEngine_.isConfigured() && !wowFlutterEngine_.isBypassed()
        ? static_cast<int>(std::lround(wowFlutterEngine_.getBaseDelaySamples())) : 0;
    const int azimuthL = azimuthFilter_.isBypassed() ? 0 : azimuthFilter_.getChannelIntegerDelay(0);
    const int azimuthR = azimuthFilter_.isBypassed() ? 0 : azimuthFilter_.getChannelIntegerDelay(1);
    const bool azimuthActive = !configuredMasterMode_ && configuredAzimuthEnabled_ && !azimuthFilter_.isBypassed();
    const int azimuthBase = azimuthFilter_.isBypassed() ? 0 : azimuthFilter_.getBaseDelaySamples();
    const int compensatedAzimuthL = azimuthActive ? azimuthL : azimuthBase;
    const int compensatedAzimuthR = azimuthActive ? azimuthR : azimuthBase;

    if (isPreciseActive())
    {
        // Precise mode deliberately disables Volterra and the differential
        // saturation FIR, leaving one nonlinear hysteresis path plus the
        // measured complex playback FIR.
        fixedLatencyPerChannel_[0] = phaseResponseFir_.getChannelLatencySamples(0) + hysteresisLatency + wowFlutterLatency + compensatedAzimuthL;
        fixedLatencyPerChannel_[1] = phaseResponseFir_.getChannelLatencySamples(1) + hysteresisLatency + wowFlutterLatency + compensatedAzimuthR;
        fixedLatencyTotal_ = std::max(fixedLatencyPerChannel_[0], fixedLatencyPerChannel_[1]);
        reportedLatency_ = fixedLatencyTotal_;
        return;
    }

    const int legacyAzimuthComp = azimuthActive ? std::max(azimuthL, azimuthR) : azimuthBase;
    fixedLatencyPerChannel_[0] = linearLatency + nonlinearLatency + wowFlutterLatency + legacyAzimuthComp;
    fixedLatencyPerChannel_[1] = fixedLatencyPerChannel_[0];
    fixedLatencyTotal_ = fixedLatencyPerChannel_[0];
    if (configuredFixedLatency_)
    {
        reportedLatency_ = fixedLatencyTotal_;
    }
    else
    {
        const int dynamicL = linearLatency + nonlinearLatency + compensatedAzimuthL +
            (!configuredMasterMode_ && configuredWowFlutterEnabled_ ? wowFlutterLatency : 0);
        const int dynamicR = linearLatency + nonlinearLatency + compensatedAzimuthR +
            (!configuredMasterMode_ && configuredWowFlutterEnabled_ ? wowFlutterLatency : 0);
        reportedLatency_ = configuredBypass_ ? 0 : std::max(dynamicL, dynamicR);
    }
}

float TapeEngine::amplitudeToDbfs(float amp) noexcept
{
    if (amp < 1.0e-5f) // Below -100 dBFS
    {
        return kMinTelemetryDb;
    }
    return 20.0f * std::log10(amp);
}

void TapeEngine::process(float* const* channelData, int numChannels, int numSamples, const AudioParams& params) noexcept
{
    ScopedNoDenormals noDenormals;

    if (channelData == nullptr || numChannels <= 0 || numSamples <= 0)
    {
        return;
    }

    const int channelsToProcess = std::min(numChannels, numChannels_);
    const int n = std::min(numSamples, maxBlockSize_);

    // Flush input denormals
    for (int ch = 0; ch < channelsToProcess; ++ch)
    {
        if (channelData[ch] != nullptr)
        {
            flushBufferDenormals(channelData[ch], n);
        }
    }

    const bool isStereo = (channelsToProcess > 1 && channelData[1] != nullptr);

    // 0. Tap clean input for bypass buffer with exact wet-path delay compensation
    const bool preciseActive = isPreciseActive();
    fixedLatencyMode_ = preciseActive || params.fixedLatency;
    phaseResponseFir_.setMasterMode(params.masterMode);
    saturation3dEngine_.setMasterMode(params.masterMode);
    hysteresisEngine_.setMasterMode(params.masterMode);
    volterraEngine_.setMasterMode(params.masterMode);
    wowFlutterEngine_.setMasterMode(params.masterMode);
    wallaceFilter_.setMasterMode(params.masterMode);
    slewRateLimiter_.setMasterMode(params.masterMode);

    const bool wantFlattest = params.masterMode || requestedFlattestLinear_;
    if (linearMasterFir_.isFlattestChannelMode() != wantFlattest ||
        configuredMasterMode_ != params.masterMode ||
        configuredAzimuthEnabled_ != params.azimuthEnabled)
    {
        configuredMasterMode_ = params.masterMode;
        configuredAzimuthEnabled_ = params.azimuthEnabled;
        linearMasterFir_.setFlattestChannelMode(wantFlattest);
        phaseResponseFir_.setFlattestChannelMode(wantFlattest);
        recalculateFixedLatency();
        ensureDryDelayCapacity();
    }
    int dryDelay[2] = { 0, 0 };
    if (fixedLatencyMode_)
    {
        // Constant latency regardless of bypass / W&F toggles: the host delays
        // every other track by this amount, giving zero relative delay.
        dryDelay[0] = preciseActive ? fixedLatencyPerChannel_[0] : fixedLatencyTotal_;
        dryDelay[1] = preciseActive ? fixedLatencyPerChannel_[1] : fixedLatencyTotal_;
        reportedLatency_ = fixedLatencyTotal_;
    }
    else
    {
        const int linearLatency = linearMasterFir_.getLatencySamples();
        dryDelay[0] += linearLatency;
        dryDelay[1] += linearLatency;
        const int volterraLat = volterraEngine_.isConfigured() ? volterraEngine_.getLatencySamples() : 0;
        const int hystLat = hysteresisEngine_.isConfigured() && !hysteresisEngine_.isBypassed()
            ? hysteresisEngine_.getLatencySamples() : 0;
        const int nonlinearLat = std::max(volterraLat, hystLat);
        dryDelay[0] += nonlinearLat;
        dryDelay[1] += nonlinearLat;
        if (!azimuthFilter_.isBypassed())
        {
            const bool azimuthActive = params.azimuthEnabled && !params.masterMode;
            dryDelay[0] += azimuthActive ? azimuthFilter_.getChannelIntegerDelay(0) : azimuthFilter_.getBaseDelaySamples();
            dryDelay[1] += azimuthActive ? azimuthFilter_.getChannelIntegerDelay(1) : azimuthFilter_.getBaseDelaySamples();
        }
        if (params.wowFlutterEnabled && params.wowFlutterDepth > 0.0001f && !wowFlutterEngine_.isBypassed())
        {
            const int wfLat = static_cast<int>(std::round(wowFlutterEngine_.getBaseDelaySamples()));
            dryDelay[0] += wfLat;
            dryDelay[1] += wfLat;
        }
        // Free-running mode: report the true wet-path latency (0 in bypass).
        reportedLatency_ = params.bypass ? 0 : std::max(dryDelay[0], dryDelay[1]);
    }
    lastDryDelay_[0] = dryDelay[0];
    lastDryDelay_[1] = dryDelay[1];

    float rawInPeakL = 0.0f;
    float rawInPeakR = 0.0f;
    float rawInSumSqL = 0.0f;
    float rawInSumSqR = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        const float valL = (channelData[0] != nullptr) ? channelData[0][i] : 0.0f;
        const float valR = isStereo ? channelData[1][i] : 0.0f;

        // Push input into dry delay circular buffer and read delayed sample
        auto& bufL = dryDelayBuffers_[0];
        size_t& wL = dryDelayWritePos_[0];
        bufL[wL] = valL;
        const size_t rL = (wL - static_cast<size_t>(dryDelay[0])) & dryDelayMask_[0];
        bypassTapL_[i] = bufL[rL];
        wL = (wL + 1) & dryDelayMask_[0];

        if (isStereo)
        {
            auto& bufR = dryDelayBuffers_[1];
            size_t& wR = dryDelayWritePos_[1];
            bufR[wR] = valR;
            const size_t rR = (wR - static_cast<size_t>(dryDelay[1])) & dryDelayMask_[1];
            bypassTapR_[i] = bufR[rR];
            wR = (wR + 1) & dryDelayMask_[1];
        }
        else
        {
            bypassTapR_[i] = 0.0f;
        }

        const float absL = std::abs(valL);
        const float absR = std::abs(valR);
        rawInPeakL = std::max(rawInPeakL, absL);
        rawInPeakR = std::max(rawInPeakR, absR);
        rawInSumSqL += valL * valL;
        rawInSumSqR += valR * valR;
    }

    // Bypass check: bit-exact clean passthrough with active input/output metering.
    // In fixed-latency mode the (delayed) dry tap is written out so bypassing
    // does not shift the track relative to the host-compensated grid.
    if (params.bypass)
    {
        if (fixedLatencyMode_)
        {
            for (int i = 0; i < n; ++i)
            {
                if (channelData[0] != nullptr)
                    channelData[0][i] = bypassTapL_[i];
                if (isStereo)
                    channelData[1][i] = bypassTapR_[i];
            }
        }
        const float inRmsLinL = std::sqrt(rawInSumSqL / n);
        const float inRmsLinR = isStereo ? std::sqrt(rawInSumSqR / n) : 0.0f;
        smoothedInRmsL_ = inRmsLinL;
        smoothedInRmsR_ = inRmsLinR;
        smoothedOutRmsL_ = inRmsLinL;
        smoothedOutRmsR_ = inRmsLinR;
        smoothedInVuL_ = inRmsLinL;
        smoothedInVuR_ = inRmsLinR;
        smoothedOutVuL_ = inRmsLinL;
        smoothedOutVuR_ = inRmsLinR;
        vuVelInL_ = 0.0f;
        vuVelInR_ = 0.0f;
        vuVelOutL_ = 0.0f;
        vuVelOutR_ = 0.0f;

        const float inRmsL = amplitudeToDbfs(inRmsLinL);
        const float inRmsR = isStereo ? amplitudeToDbfs(inRmsLinR) : kMinTelemetryDb;
        telemetry_.inPeakL = amplitudeToDbfs(rawInPeakL);
        telemetry_.inPeakR = isStereo ? amplitudeToDbfs(rawInPeakR) : kMinTelemetryDb;
        telemetry_.outPeakL = telemetry_.inPeakL;
        telemetry_.outPeakR = telemetry_.inPeakR;
        telemetry_.inRmsL = inRmsL;
        telemetry_.inRmsR = inRmsR;
        telemetry_.outRmsL = inRmsL;
        telemetry_.outRmsR = inRmsR;
        const float inVuLVal = std::clamp(inRmsL - nominal0vuRmsDbfs_, -30.0f, +12.0f);
        const float inVuRVal = isStereo ? std::clamp(inRmsR - nominal0vuRmsDbfs_, -30.0f, +12.0f) : -30.0f;
        telemetry_.inVuL = inVuLVal;
        telemetry_.inVuR = inVuRVal;
        telemetry_.inVuPeak = telemetry_.inPeakL;
        telemetry_.outVuL = inVuLVal;
        telemetry_.outVuR = inVuRVal;
        telemetry_.vuLevelL = inVuLVal;
        telemetry_.vuLevelR = inVuRVal;
        telemetry_.thdPercent = 0.0f;
        return;
    }

    // 1. Input Gain Stage with smooth linear ramp interpolation (per-channel)
    const float inDbL = params.perChannelGain ? params.inputGainDbL : params.inputGainDb;
    const float inDbR = params.perChannelGain ? params.inputGainDbR : params.inputGainDb;
    const float targetInGainL = params.inputMuteL ? 0.0f : std::pow(10.0f, inDbL / 20.0f);
    const float targetInGainR = params.inputMuteR ? 0.0f : std::pow(10.0f, inDbR / 20.0f);
    const float inGainStepL = (targetInGainL - prevInGain_[0]) / static_cast<float>(n);
    const float inGainStepR = (targetInGainR - prevInGain_[1]) / static_cast<float>(n);
    float inGainL = prevInGain_[0];
    float inGainR = prevInGain_[1];

    float postGainInPeakL = 0.0f;
    float postGainInPeakR = 0.0f;
    float postGainInSumSqL = 0.0f;
    float postGainInSumSqR = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        inGainL += inGainStepL;
        inGainR += inGainStepR;
        if (channelData[0] != nullptr)
        {
            const float valL = channelData[0][i] * inGainL;
            channelData[0][i] = valL;
            const float absL = std::abs(valL);
            postGainInPeakL = std::max(postGainInPeakL, absL);
            postGainInSumSqL += valL * valL;
        }
        if (isStereo)
        {
            const float valR = channelData[1][i] * inGainR;
            channelData[1][i] = valR;
            const float absR = std::abs(valR);
            postGainInPeakR = std::max(postGainInPeakR, absR);
            postGainInSumSqR += valR * valR;
        }
    }
    prevInGain_[0] = targetInGainL;
    prevInGain_[1] = targetInGainR;

    const float driveRmsL = std::sqrt(std::max(0.0f, postGainInSumSqL / static_cast<float>(n)));
    const float driveRmsR = std::sqrt(std::max(0.0f, postGainInSumSqR / static_cast<float>(n)));
    const float driveRms = std::max(driveRmsL, driveRmsR);
    const float driveVu = amplitudeToDbfs(driveRms) - nominal0vuRmsDbfs_;
    const bool volterraInRange = driveVu >= volterraEngine_.getMinLevelVu() && driveVu <= volterraEngine_.getMaxLevelVu();
    const bool useMeasuredVolterra = !preciseActive && volterraEngine_.isConfigured() && params.useMeasuredVolterra && volterraInRange;

    if (!useMeasuredVolterra)
        slewRateLimiter_.process(channelData, channelsToProcess, n, params.slewRateLimiter);
    dispersionFilter_.process(channelData, channelsToProcess, n,
                              params.phaseDispersion && !params.masterMode && !preciseActive);

    const int nonlinearDelay = useMeasuredVolterra ? volterraEngine_.getLatencySamples() : 0;

    if (nonlinearDelay != prevThdNonlinearDelay_ || useMeasuredVolterra != prevThdAcEnabled_)
    {
        thdEstimator_.resetProjection();
        thdAcDcX1_.fill(0.0f);
        thdAcDcY1_.fill(0.0f);
        for (int ch = 0; ch < kMaxChannels; ++ch)
            std::fill(thdAlignDelayBuffers_[static_cast<size_t>(ch)].begin(),
                      thdAlignDelayBuffers_[static_cast<size_t>(ch)].end(), 0.0f);
        prevThdNonlinearDelay_ = nonlinearDelay;
        prevThdAcEnabled_ = useMeasuredVolterra;
    }

    auto captureCleanForThd = [&]() noexcept
    {
        const size_t delaySamples = static_cast<size_t>(std::clamp(nonlinearDelay, 0, static_cast<int>(thdAlignMask_)));
        for (int i = 0; i < n; ++i)
        {
            float xL = (channelData[0] != nullptr) ? channelData[0][i] : 0.0f;
            float xR = isStereo ? channelData[1][i] : 0.0f;
            auto& dL = thdAlignDelayBuffers_[0];
            size_t& wL = thdAlignWritePos_[0];
            dL[wL] = xL;
            cleanTapL_[static_cast<size_t>(i)] = dL[(wL - delaySamples) & thdAlignMask_];
            wL = (wL + 1) & thdAlignMask_;

            if (isStereo)
            {
                auto& dR = thdAlignDelayBuffers_[1];
                size_t& wR = thdAlignWritePos_[1];
                dR[wR] = xR;
                cleanTapR_[static_cast<size_t>(i)] = dR[(wR - delaySamples) & thdAlignMask_];
                wR = (wR + 1) & thdAlignMask_;
            }
            else
            {
                cleanTapR_[static_cast<size_t>(i)] = 0.0f;
            }
        }
    };

    if (useMeasuredVolterra)
    {
        captureCleanForThd();
        volterraEngine_.process(channelData, channelsToProcess, n);
        const float* satTapR = isStereo ? channelData[1] : nullptr;
        const float* cleanTapR = isStereo ? cleanTapR_.data() : nullptr;
        thdEstimator_.process(cleanTapL_.data(), cleanTapR,
                              channelData[0], satTapR, n);
    }
    else
    {
        const float fundamentalL = thdEstimator_.estimateFundamentalHz(channelData[0], n);
        const float fundamentalR = isStereo ? thdEstimator_.estimateFundamentalHz(channelData[1], n) : fundamentalL;
        hysteresisEngine_.setFundamental(fundamentalL, fundamentalR);
        if (!preciseActive)
            saturation3dEngine_.process(channelData, channelsToProcess, n);

        // Compute distortion metering against a smooth, memoryless 3% MOL reference tap
        // on the pre-hysteresis signal so 512x512 LUT quantization and DC remanence tails
        // never trigger false THD spikes during quiet passages or silence transitions.
        const bool hystActiveForMeter = hysteresisEngine_.isConfigured() && !hysteresisEngine_.isBypassed();
        const float driveScale = thdMolDriveScale_;
        if (hystActiveForMeter && driveScale > 0.0f)
        {
            const float invScale = 1.0f / driveScale;
            for (int i = 0; i < n; ++i)
            {
                if (channelData[0] != nullptr)
                {
                    const float xL = channelData[0][i];
                    cleanTapL_[static_cast<size_t>(i)] = xL;
                    const float vL = xL * driveScale;
                    const float vL2 = vL * vL;
                    thdMeterSatL_[static_cast<size_t>(i)] = (vL / std::sqrt(std::sqrt(1.0f + vL2 * vL2))) * invScale;
                }
                if (isStereo)
                {
                    const float xR = channelData[1][i];
                    cleanTapR_[static_cast<size_t>(i)] = xR;
                    const float vR = xR * driveScale;
                    const float vR2 = vR * vR;
                    thdMeterSatR_[static_cast<size_t>(i)] = (vR / std::sqrt(std::sqrt(1.0f + vR2 * vR2))) * invScale;
                }
            }
            thdEstimator_.process(channelData[0] != nullptr ? cleanTapL_.data() : nullptr,
                                  isStereo ? cleanTapR_.data() : nullptr,
                                  channelData[0] != nullptr ? thdMeterSatL_.data() : nullptr,
                                  isStereo ? thdMeterSatR_.data() : nullptr,
                                  n);
        }
        else if (channelData[0] != nullptr)
        {
            thdEstimator_.process(channelData[0], isStereo ? channelData[1] : nullptr,
                                  channelData[0], isStereo ? channelData[1] : nullptr, n);
        }

        hysteresisEngine_.process(channelData, channelsToProcess, n);
    }

    // 5. Playback linear stage. Precise mode uses one measured complex FIR per
    // level instead of adding the legacy minimum-phase/differential FIR paths.
    if (preciseActive)
    {
        phaseResponseFir_.process(channelData, channelsToProcess, n);
    }
    else
    {
        linearMasterFir_.process(channelData, channelsToProcess, n);

        // Fallback filters (transparent passthrough when linearMasterFir_ is active)
        subBassHpFilter_.process(channelData, channelsToProcess, n);
        if (channelsToProcess > 0 && channelData[0] != nullptr)
            headBumpFilter_.processChannel(0, channelData[0], n);
        if (channelsToProcess > 1 && channelData[1] != nullptr)
            headBumpFilterR_.processChannel(1, channelData[1], n);
        for (int ch = 2; ch < channelsToProcess; ++ch)
            headBumpFilter_.processChannel(ch, channelData[ch], n);
        wallaceFilter_.process(channelData, channelsToProcess, n);
    }

    // 7. Tape hiss is generated before transport modulation so it follows tape speed.
    if (!params.masterMode && params.noiseEnabled && params.noiseLevel > 0.0001f)
    {
        noiseGenerator_.setLevelMultiplier(params.noiseLevel);
        noiseGenerator_.processAddHiss(channelData, channelsToProcess, n);
    }

    // 8. Wow & Flutter Modulation Engine (Capstan/reel sinusoidal + shaped flutter delay)
    wowFlutterEngine_.setFixedLatency(fixedLatencyMode_);
    if (fixedLatencyMode_)
    {
        // Fixed base delay with bounded phase wraps preserves multitrack alignment.
        const float effDepth = (!params.masterMode && params.wowFlutterEnabled && params.wowFlutterDepth > 0.0001f)
                                   ? params.wowFlutterDepth : 0.0f;
        wowFlutterEngine_.setDepth(effDepth);
        wowFlutterEngine_.setHostPosition(params.hostTimeSeconds, params.transportSync);
        wowFlutterEngine_.process(channelData, channelsToProcess, n);
    }
    else if (!params.masterMode && params.wowFlutterEnabled && params.wowFlutterDepth > 0.0001f)
    {
        wowFlutterEngine_.setDepth(params.wowFlutterDepth);
        wowFlutterEngine_.setHostPosition(params.hostTimeSeconds, params.transportSync);
        wowFlutterEngine_.process(channelData, channelsToProcess, n);
    }

    // 9. Electronics noise belongs to the playback/input chain and is not speed-modulated.
    if (!params.masterMode && params.noiseEnabled && params.noiseLevel > 0.0001f)
        noiseGenerator_.processAddElectronics(channelData, channelsToProcess, n);

    // 10. Azimuth Allpass Filter (1st-order Thiran Allpass, symmetric delay +-Delta/2)
    azimuthFilter_.process(channelData, channelsToProcess, n, params.azimuthEnabled && !params.masterMode);

    // 11. Dry / Wet Mix stage (phase-aligned linear crossfade with bit-exact passthrough when 0%)
    const float wetRatio = std::clamp(params.dryWet, 0.0f, 1.0f);
    const float wetRatioL = params.monitorTapeL ? wetRatio : 0.0f;
    const float wetRatioR = params.monitorTapeR ? wetRatio : 0.0f;
    const float dryRatioL = 1.0f - wetRatioL;
    const float dryRatioR = 1.0f - wetRatioR;

    if (wetRatioL < 0.9999f || wetRatioR < 0.9999f)
    {
        for (int i = 0; i < n; ++i)
        {
            if (channelData[0] != nullptr)
            {
                channelData[0][i] = flushDenormal(dryRatioL * bypassTapL_[i] + wetRatioL * channelData[0][i]);
            }
            if (isStereo)
            {
                channelData[1][i] = flushDenormal(dryRatioR * bypassTapR_[i] + wetRatioR * channelData[1][i]);
            }
        }
    }

    // 12. Output Gain Stage with smooth linear ramp interpolation (per-channel)
    // Applied to the final mixed output so output gain never changes the dry/wet saturation balance
    const float outDbL = params.perChannelGain ? params.outputGainDbL : params.outputGainDb;
    const float outDbR = params.perChannelGain ? params.outputGainDbR : params.outputGainDb;
    const float targetOutGainL = params.outputMuteL ? 0.0f : std::pow(10.0f, outDbL / 20.0f);
    const float targetOutGainR = params.outputMuteR ? 0.0f : std::pow(10.0f, outDbR / 20.0f);
    const float outGainStepL = (targetOutGainL - prevOutGain_[0]) / static_cast<float>(n);
    const float outGainStepR = (targetOutGainR - prevOutGain_[1]) / static_cast<float>(n);
    float outGainL = prevOutGain_[0];
    float outGainR = prevOutGain_[1];

    for (int i = 0; i < n; ++i)
    {
        outGainL += outGainStepL;
        outGainR += outGainStepR;
        if (channelData[0] != nullptr)
        {
            channelData[0][i] = flushDenormal(channelData[0][i] * outGainL);
        }
        if (isStereo)
        {
            channelData[1][i] = flushDenormal(channelData[1][i] * outGainR);
        }
    }
    prevOutGain_[0] = targetOutGainL;
    prevOutGain_[1] = targetOutGainR;

    // Measure final output peaks and energy
    float outPeakL = 0.0f;
    float outPeakR = 0.0f;
    float outSumSqL = 0.0f;
    float outSumSqR = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        if (channelData[0] != nullptr)
        {
            const float absVal = std::abs(channelData[0][i]);
            outPeakL = std::max(outPeakL, absVal);
            outSumSqL += channelData[0][i] * channelData[0][i];
        }
        if (isStereo)
        {
            const float absVal = std::abs(channelData[1][i]);
            outPeakR = std::max(outPeakR, absVal);
            outSumSqR += channelData[1][i] * channelData[1][i];
        }
    }

    // 12. Update Telemetry metrics
    // Raw incoming RMS: pre-gain for linear digital peak/RMS bargraph
    const float rawInRmsBlockL = std::sqrt(rawInSumSqL / n);
    const float rawInRmsBlockR = isStereo ? std::sqrt(rawInSumSqR / n) : 0.0f;

    // Post-gain RMS: drives tape medium, measured for calibrated analog VU meter
    const float postGainInRmsBlockL = std::sqrt(postGainInSumSqL / n);
    const float postGainInRmsBlockR = isStereo ? std::sqrt(postGainInSumSqR / n) : 0.0f;

    const float outRmsBlockL = std::sqrt(outSumSqL / n);
    const float outRmsBlockR = isStereo ? std::sqrt(outSumSqR / n) : 0.0f;

    // Responsive block-rate RMS smoothing (~100 ms integration time constant per IEC 60268-10 / AES17)
    // Applied to RAW input for the digital peak/RMS meter
    const float alphaRms = std::exp(-static_cast<float>(n) / (static_cast<float>(sampleRate_) * 0.100f));
    smoothedInRmsL_ = (1.0f - alphaRms) * rawInRmsBlockL + alphaRms * smoothedInRmsL_;
    smoothedInRmsR_ = (1.0f - alphaRms) * rawInRmsBlockR + alphaRms * smoothedInRmsR_;
    smoothedOutRmsL_ = (1.0f - alphaRms) * outRmsBlockL + alphaRms * smoothedOutRmsL_;
    smoothedOutRmsR_ = (1.0f - alphaRms) * outRmsBlockR + alphaRms * smoothedOutRmsR_;

    // ANSI C16.5 / IEC 60268-17 VU standard 2nd-order ballistic integrator:
    // zeta = 0.813, wn = 13.5 rad/s -> 99% rise in ~302 ms with ~1.16% overshoot.
    const float blockDt = static_cast<float>(n) / static_cast<float>(sampleRate_ > 0.0 ? sampleRate_ : 48000.0);
    const int subSteps = std::max(1, static_cast<int>(std::ceil(blockDt / 0.001f)));
    const float subDt = blockDt / static_cast<float>(subSteps);
    constexpr float kVuWn = 14.1f;
    constexpr float kVuZeta = 0.813f;
    constexpr float kVuWn2 = kVuWn * kVuWn;
    constexpr float kVuDamp = 2.0f * kVuZeta * kVuWn;
    const auto stepVuBallistic = [subSteps, subDt](float& y, float& v, float target) noexcept
    {
        for (int s = 0; s < subSteps; ++s)
        {
            const float a = kVuWn2 * (target - y) - kVuDamp * v;
            v += a * subDt;
            y = std::max(0.0f, y + v * subDt);
        }
    };
    stepVuBallistic(smoothedInVuL_, vuVelInL_, postGainInRmsBlockL);
    stepVuBallistic(smoothedInVuR_, vuVelInR_, postGainInRmsBlockR);
    stepVuBallistic(smoothedOutVuL_, vuVelOutL_, outRmsBlockL);
    stepVuBallistic(smoothedOutVuR_, vuVelOutR_, outRmsBlockR);

    telemetry_.inPeakL = amplitudeToDbfs(rawInPeakL);
    telemetry_.inPeakR = isStereo ? amplitudeToDbfs(rawInPeakR) : kMinTelemetryDb;
    telemetry_.outPeakL = amplitudeToDbfs(outPeakL);
    telemetry_.outPeakR = isStereo ? amplitudeToDbfs(outPeakR) : kMinTelemetryDb;
    telemetry_.inRmsL = amplitudeToDbfs(smoothedInRmsL_);
    telemetry_.inRmsR = isStereo ? amplitudeToDbfs(smoothedInRmsR_) : kMinTelemetryDb;
    telemetry_.outRmsL = amplitudeToDbfs(smoothedOutRmsL_);
    telemetry_.outRmsR = isStereo ? amplitudeToDbfs(smoothedOutRmsR_) : kMinTelemetryDb;

    // Calibrated VU levels in dB VU: 0 VU = nominal0vuRmsDbfs_
    const float inVuLVal = std::clamp(amplitudeToDbfs(smoothedInVuL_) - nominal0vuRmsDbfs_, -30.0f, +12.0f);
    const float inVuRVal = isStereo ? std::clamp(amplitudeToDbfs(smoothedInVuR_) - nominal0vuRmsDbfs_, -30.0f, +12.0f) : -30.0f;
    const float outVuLVal = std::clamp(amplitudeToDbfs(smoothedOutVuL_) - nominal0vuRmsDbfs_, -30.0f, +12.0f);
    const float outVuRVal = isStereo ? std::clamp(amplitudeToDbfs(smoothedOutVuR_) - nominal0vuRmsDbfs_, -30.0f, +12.0f) : -30.0f;

    telemetry_.inVuL = inVuLVal;
    telemetry_.inVuR = inVuRVal;
    telemetry_.inVuPeak = amplitudeToDbfs(std::max(postGainInPeakL, postGainInPeakR));
    telemetry_.outVuL = outVuLVal;
    telemetry_.outVuR = outVuRVal;
    telemetry_.vuLevelL = outVuLVal;
    telemetry_.vuLevelR = outVuRVal;
    const float thdWetL = thdEstimator_.getThdPercentL() * wetRatioL;
    const float thdWetR = isStereo ? (thdEstimator_.getThdPercentR() * wetRatioR) : 0.0f;
    telemetry_.thdPercent = std::max(thdWetL, thdWetR);
}

TelemetryData TapeEngine::getTelemetry() const noexcept
{
    return telemetry_;
}

} // namespace tapedb
