#include "TapeDbAudioProcessor.hpp"
#include "TapeDbAudioProcessorEditor.hpp"

#include <cmath>
#include <utility>

namespace
{
    int profileIndexFromRaw(float rawValue) noexcept
    {
        return juce::jlimit(0, 3, juce::roundToInt(rawValue));
    }
}

TapeDbAudioProcessor::TapeDbAudioProcessor()
    : AudioProcessor(BusesProperties()
                     .withInput("Input", juce::AudioChannelSet::stereo(), true)
                     .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "PARAMETERS", createParameterLayout())
{
    inputGainParam_ = apvts_.getRawParameterValue(kParamInputGain);
    outputGainParam_ = apvts_.getRawParameterValue(kParamOutputGain);
    bypassParam_ = apvts_.getRawParameterValue(kParamBypass);
    dryWetParam_ = apvts_.getRawParameterValue(kParamDryWet);
    noiseEnabledParam_ = apvts_.getRawParameterValue(kParamNoiseEnabled);
    noiseLevelParam_ = apvts_.getRawParameterValue(kParamNoiseLevel);
    wowFlutterEnabledParam_ = apvts_.getRawParameterValue(kParamWowFlutterEnabled);
    wowFlutterDepthParam_ = apvts_.getRawParameterValue(kParamWowFlutterDepth);
    transportSyncParam_ = apvts_.getRawParameterValue(kParamTransportSync);
    gainMatchParam_ = apvts_.getRawParameterValue(kParamGainMatch);
    fixedLatencyParam_ = apvts_.getRawParameterValue(kParamFixedLatency);
    phaseDispersionParam_ = apvts_.getRawParameterValue(kParamPhaseDispersion);
    slewRateLimiterParam_ = apvts_.getRawParameterValue(kParamSlewRateLimiter);
    azimuthEnabledParam_ = apvts_.getRawParameterValue(kParamAzimuthEnabled);
    simulationProfileParam_ = apvts_.getRawParameterValue(kParamSimulationProfile);
    preciseSimulationParam_ = apvts_.getRawParameterValue(kParamPreciseSimulation);
    flattestLinearParam_ = apvts_.getRawParameterValue(kParamFlattestLinear);

    for (const char* id : {kParamInputGain, kParamOutputGain, kParamGainMatch,
                           kParamNoiseEnabled, kParamWowFlutterEnabled, kParamTransportSync,
                           kParamFixedLatency, kParamPhaseDispersion, kParamSlewRateLimiter,
                           kParamAzimuthEnabled, kParamPreciseSimulation, kParamFlattestLinear,
                           kParamSimulationProfile, kParamBypass})
        apvts_.addParameterListener(id, this);

    {
        const juce::ScopedLock lock(getCallbackLock());
        applyProcessingModeLocked();
    }

    // Initial preset discovery and loading
    auto discovered = getDiscoveredPresets();
    if (!discovered.isEmpty())
    {
        auto isPresetUnlocked = [this](const juce::File& f) -> bool {
            if (!f.hasFileExtension("tpdb"))
                return true;
            const auto hdr = tapedb::LicenseManager::inspectTpdbHeader(f);
            return hdr.valid && (hdr.isFree || licenseManager_.isProfileUnlocked(hdr.profileId));
        };

        // Try to load unlocked Elektronika + TDK by default, then any unlocked TDK, then any unlocked preset
        int defaultIdx = -1;
        for (int i = 0; i < discovered.size(); ++i)
        {
            if (!isPresetUnlocked(discovered[i]))
                continue;
            const auto name = discovered[i].getFileName();
            const bool isElektronika = name.containsIgnoreCase("Elektronika") || name.contains("Электроника");
            const bool isTdk = name.containsIgnoreCase("TDK");
            if (isElektronika && isTdk)
            {
                defaultIdx = i;
                break;
            }
        }
        if (defaultIdx < 0)
        {
            for (int i = 0; i < discovered.size(); ++i)
            {
                if (isPresetUnlocked(discovered[i]) && discovered[i].getFileName().containsIgnoreCase("TDK"))
                {
                    defaultIdx = i;
                    break;
                }
            }
        }
        if (defaultIdx < 0)
        {
            for (int i = 0; i < discovered.size(); ++i)
            {
                if (isPresetUnlocked(discovered[i]))
                {
                    defaultIdx = i;
                    break;
                }
            }
        }

        bool loaded = false;
        if (defaultIdx >= 0)
            loaded = loadPresetFromDirectory(discovered[defaultIdx]);
        if (!loaded)
        {
            for (int i = 0; i < discovered.size(); ++i)
            {
                if (i != defaultIdx && isPresetUnlocked(discovered[i]) && loadPresetFromDirectory(discovered[i]))
                    break;
            }
        }
    }
}

TapeDbAudioProcessor::~TapeDbAudioProcessor()
{
    cancelPendingUpdate();
    for (const char* id : {kParamInputGain, kParamOutputGain, kParamGainMatch,
                           kParamNoiseEnabled, kParamWowFlutterEnabled, kParamTransportSync,
                           kParamFixedLatency, kParamPhaseDispersion, kParamSlewRateLimiter,
                           kParamAzimuthEnabled, kParamPreciseSimulation, kParamFlattestLinear,
                           kParamSimulationProfile, kParamBypass})
        apvts_.removeParameterListener(id, this);
}

juce::AudioProcessorValueTreeState::ParameterLayout TapeDbAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    // Input Gain: -24.0 dB to +24.0 dB, default 0.0 dB
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{kParamInputGain, 1},
        "Input Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")
    ));

    // Output Gain: -24.0 dB to +24.0 dB, default 0.0 dB
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{kParamOutputGain, 1},
        "Output Gain",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f),
        0.0f,
        juce::AudioParameterFloatAttributes().withLabel("dB")
    ));

    // Bypass: bool, default false
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamBypass, 1},
        "Bypass",
        false
    ));

    // Dry / Wet: 0.0% to 100.0%, default 100.0%
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{kParamDryWet, 1},
        "Dry / Wet",
        juce::NormalisableRange<float>(0.0f, 100.0f, 0.1f),
        100.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")
    ));

    // Noise Enabled: bool, default true
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamNoiseEnabled, 1},
        "Tape Noise",
        true
    ));

    // Noise Level: 0.0% to 200.0%, default 100.0%
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{kParamNoiseLevel, 1},
        "Noise Level",
        juce::NormalisableRange<float>(0.0f, 200.0f, 1.0f),
        100.0f,
        juce::AudioParameterFloatAttributes().withLabel("%")
    ));

    // Wow & Flutter Enabled: bool, default true
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamWowFlutterEnabled, 1},
        "Wow & Flutter",
        true
    ));

    // Wow & Flutter Depth Multiplier: 0.0x to 10.0x, center 1.0x (skewed)
    juce::NormalisableRange<float> wfRange(0.0f, 10.0f, 0.01f);
    wfRange.setSkewForCentre(1.0f);
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{kParamWowFlutterDepth, 1},
        "W&F Depth",
        wfRange,
        1.0f,
        juce::AudioParameterFloatAttributes().withLabel("x")
    ));

    // Multitrack Transport Sync: bool, default true
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamTransportSync, 1},
        "Multitrack Sync",
        true
    ));

    // Gain Match: bool, default false
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamGainMatch, 1},
        "Gain Match",
        false
    ));

    // Fixed Latency: constant host-compensated delay (zero relative track delay,
    // no transport drift/splices). Default true - safe for parallel drum mixing.
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamFixedLatency, 1},
        "Fixed Latency",
        true
    ));

    // Phase Dispersion: 2-stage all-pass (head bump LF + gap loss HF), default true
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamPhaseDispersion, 1},
        "Phase Dispersion",
        true
    ));

    // Slew Rate Limiter: record head eddy current & gap loss slope limits, default true
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamSlewRateLimiter, 1},
        "Slew Rate Limiter",
        true
    ));

    // Head Azimuth: interchannel delay & high-frequency phase skew, default true
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamAzimuthEnabled, 1},
        "Head Azimuth",
        true
    ));

    // Simulation Profile: Quick preset modes
    juce::StringArray profileChoices = {
        "Precise Simulation",
        "Perfect Master",
        "Minimum Delay",
        "Custom"
    };
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{kParamSimulationProfile, 1},
        "Simulation Profile",
        profileChoices,
        0
    ));

    // Precise Simulation: measured per-level complex FIR. Default matches the
    // existing Precise Simulation profile; switching it off is bit-legacy.
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamPreciseSimulation, 1},
        "Precise Simulation",
        true
    ));

    // Flattest Channel Linear: Symmetrical mastering response
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{kParamFlattestLinear, 1},
        "Flattest Channel Linear",
        false
    ));

    return { params.begin(), params.end() };
}

TapeDbAudioProcessor::ProcessingMode TapeDbAudioProcessor::getProfileDefaults(int profileIndex) noexcept
{
    ProcessingMode mode;
    mode.simulationProfile = juce::jlimit(0, 3, profileIndex);

    if (mode.simulationProfile == 1)
    {
        mode.noiseEnabled = false;
        mode.wowFlutterEnabled = false;
        mode.phaseDispersion = false;
        mode.slewRateLimiter = false;
        mode.azimuthEnabled = false;
        mode.preciseSimulation = false;
        mode.flattestLinear = true;
        mode.masterMode = true;
    }
    else if (mode.simulationProfile == 2)
    {
        mode.noiseEnabled = false;
        mode.wowFlutterEnabled = false;
        mode.transportSync = false;
        mode.fixedLatency = false;
        mode.phaseDispersion = false;
        mode.slewRateLimiter = false;
        mode.azimuthEnabled = false;
        mode.preciseSimulation = false;
        mode.flattestLinear = true;
    }

    return mode;
}

TapeDbAudioProcessor::ProcessingMode TapeDbAudioProcessor::resolveProcessingMode() const noexcept
{
    const int profileIndex = simulationProfileParam_ != nullptr
        ? profileIndexFromRaw(simulationProfileParam_->load(std::memory_order_relaxed))
        : 3;
    auto mode = getProfileDefaults(profileIndex);

    if (mode.simulationProfile == 3)
    {
        const auto readBool = [](std::atomic<float>* parameter, bool fallback)
        {
            return parameter == nullptr ? fallback : parameter->load(std::memory_order_relaxed) > 0.5f;
        };

        mode.noiseEnabled = readBool(noiseEnabledParam_, true);
        mode.wowFlutterEnabled = readBool(wowFlutterEnabledParam_, true);
        mode.transportSync = readBool(transportSyncParam_, true);
        mode.fixedLatency = readBool(fixedLatencyParam_, true);
        mode.phaseDispersion = readBool(phaseDispersionParam_, true);
        mode.slewRateLimiter = readBool(slewRateLimiterParam_, true);
        mode.azimuthEnabled = readBool(azimuthEnabledParam_, true);
        mode.preciseSimulation = readBool(preciseSimulationParam_, true);
        mode.flattestLinear = readBool(flattestLinearParam_, false);
    }

    mode.bypass = bypassParam_ != nullptr && bypassParam_->load(std::memory_order_relaxed) > 0.5f;
    mode.masterMode = mode.simulationProfile == 1;
    return mode;
}

void TapeDbAudioProcessor::applyProfileParameters(int profileIndex)
{
    const auto mode = getProfileDefaults(profileIndex);
    if (mode.simulationProfile == 3)
        return;

    const std::pair<const char*, bool> values[] = {
        {kParamNoiseEnabled, mode.noiseEnabled},
        {kParamWowFlutterEnabled, mode.wowFlutterEnabled},
        {kParamTransportSync, mode.transportSync},
        {kParamFixedLatency, mode.fixedLatency},
        {kParamPhaseDispersion, mode.phaseDispersion},
        {kParamSlewRateLimiter, mode.slewRateLimiter},
        {kParamAzimuthEnabled, mode.azimuthEnabled},
        {kParamPreciseSimulation, mode.preciseSimulation},
        {kParamFlattestLinear, mode.flattestLinear}
    };

    for (const auto& [id, enabled] : values)
    {
        if (auto* parameter = apvts_.getParameter(id))
            parameter->setValueNotifyingHost(parameter->convertTo0to1(enabled ? 1.0f : 0.0f));
    }
}

void TapeDbAudioProcessor::setUserAdjustingInputGain(bool adjusting) noexcept
{
    userAdjustingInputGain_.store(adjusting, std::memory_order_relaxed);
    auto* outputParameter = apvts_.getParameter(kParamOutputGain);
    if (outputParameter == nullptr)
        return;

    if (adjusting)
    {
        if (gainMatchActive_.load(std::memory_order_relaxed)
            && !outputGestureActiveFromInput_.exchange(true, std::memory_order_acq_rel))
        {
            outputParameter->beginChangeGesture();
        }
    }
    else
    {
        if (outputGestureActiveFromInput_.exchange(false, std::memory_order_acq_rel))
            outputParameter->endChangeGesture();
    }
}

void TapeDbAudioProcessor::setGainMatchActive(bool enabled) noexcept
{
    gainMatchActive_.store(enabled, std::memory_order_relaxed);

    if (enabled)
    {
        const float input = inputGainParam_ != nullptr ? inputGainParam_->load(std::memory_order_relaxed) : 0.0f;
        const float output = outputGainParam_ != nullptr ? outputGainParam_->load(std::memory_order_relaxed) : 0.0f;
        gainMatchBaselineDb_.store(input + output, std::memory_order_relaxed);
    }
    else
    {
        gainMatchBaselineDb_.store(0.0f, std::memory_order_relaxed);
    }
}

void TapeDbAudioProcessor::compensateGainMatch(const juce::String& changedParameterID, float newValue) noexcept
{
    if (!gainMatchActive_.load(std::memory_order_relaxed))
        return;

    if (changedParameterID == kParamInputGain)
    {
        auto* outputParameter = apvts_.getParameter(kParamOutputGain);
        if (outputParameter == nullptr)
            return;

        const float target = juce::jlimit(-24.0f, 24.0f,
            gainMatchBaselineDb_.load(std::memory_order_relaxed) - newValue);
        const float targetNorm = outputParameter->convertTo0to1(target);

        juce::ScopedValueSetter<bool> guard(updatingGainMatchParameters_, true);
        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (!hasProgrammaticOutputWindow_.exchange(true, std::memory_order_relaxed)
            || (nowMs - lastProgrammaticOutputTimeMs_.load(std::memory_order_relaxed)) > 400.0)
        {
            programmaticOutputMinDb_.store(target, std::memory_order_relaxed);
            programmaticOutputMaxDb_.store(target, std::memory_order_relaxed);
        }
        else
        {
            programmaticOutputMinDb_.store(std::min(programmaticOutputMinDb_.load(std::memory_order_relaxed), target),
                                           std::memory_order_relaxed);
            programmaticOutputMaxDb_.store(std::max(programmaticOutputMaxDb_.load(std::memory_order_relaxed), target),
                                           std::memory_order_relaxed);
        }
        lastProgrammaticOutputTimeMs_.store(nowMs, std::memory_order_relaxed);

        const bool manageGestureHere =
            !outputGestureActiveFromInput_.load(std::memory_order_relaxed)
            && juce::MessageManager::getInstanceWithoutCreating() != nullptr
            && juce::MessageManager::getInstanceWithoutCreating()->isThisTheMessageThread();
        if (manageGestureHere)
            outputParameter->beginChangeGesture();

        outputParameter->setValueNotifyingHost(targetNorm);

        if (manageGestureHere)
            outputParameter->endChangeGesture();

        pendingGainMatchNotifyOutput_.store(true, std::memory_order_release);
        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
            triggerAsyncUpdate();
    }
    else if (changedParameterID == kParamOutputGain)
    {
        // Ignore delayed host echoes of our own Gain Match Output updates
        // while Input is driving Output, unless the user is directly adjusting Output
        // or the host/test explicitly moved Output outside the recent programmatic range.
        if (!userAdjustingOutputGain_.load(std::memory_order_relaxed))
        {
            if (userAdjustingInputGain_.load(std::memory_order_relaxed))
                return;

            if (hasProgrammaticOutputWindow_.load(std::memory_order_relaxed))
            {
                const double elapsedMs = juce::Time::getMillisecondCounterHiRes()
                                       - lastProgrammaticOutputTimeMs_.load(std::memory_order_relaxed);
                const float minDb = programmaticOutputMinDb_.load(std::memory_order_relaxed);
                const float maxDb = programmaticOutputMaxDb_.load(std::memory_order_relaxed);
                if (elapsedMs >= 0.0 && elapsedMs <= 400.0 && newValue >= minDb - 0.1f && newValue <= maxDb + 0.1f)
                    return;
            }
        }

        hasProgrammaticOutputWindow_.store(false, std::memory_order_relaxed);

        // Web-stand Gain Match semantics: adjusting Output never moves Input,
        // and updates the preserved gain-match balance so subsequent Input turns
        // maintain the new offset.
        const float input = inputGainParam_ != nullptr ? inputGainParam_->load(std::memory_order_relaxed) : 0.0f;
        gainMatchBaselineDb_.store(input + newValue, std::memory_order_relaxed);
    }
}

void TapeDbAudioProcessor::handleAsyncUpdate()
{
    if (pendingGainMatchNotifyInput_.exchange(false, std::memory_order_acq_rel))
    {
        if (auto* p = apvts_.getParameter(kParamInputGain))
            p->sendValueChangedMessageToListeners(p->getValue());
    }
    if (pendingGainMatchNotifyOutput_.exchange(false, std::memory_order_acq_rel))
    {
        if (auto* p = apvts_.getParameter(kParamOutputGain))
            p->sendValueChangedMessageToListeners(p->getValue());
    }
}

void TapeDbAudioProcessor::parameterChanged(const juce::String& parameterID, float newValue)
{
    // Profile and gain-match updates notify the host synchronously. Let those
    // nested callbacks update APVTS/UI without reapplying the processing mode.
    if (restoringState_ || updatingProfileParameters_ || updatingGainMatchParameters_)
        return;

    if (parameterID == kParamGainMatch)
    {
        setGainMatchActive(newValue > 0.5f);
        return;
    }

    if (parameterID == kParamInputGain || parameterID == kParamOutputGain)
    {
        compensateGainMatch(parameterID, newValue);
        return;
    }

    if (parameterID == kParamSimulationProfile)
    {
        const int profileIndex = profileIndexFromRaw(newValue);
        juce::ScopedValueSetter<bool> guard(updatingProfileParameters_, true);
        applyProfileParameters(profileIndex);
    }
    else if (parameterID == kParamBypass)
    {
        // Bypass is independent of the simulation profiles.
    }
    else if (parameterID == kParamNoiseEnabled || parameterID == kParamWowFlutterEnabled ||
             parameterID == kParamTransportSync || parameterID == kParamFixedLatency ||
             parameterID == kParamPhaseDispersion || parameterID == kParamSlewRateLimiter ||
             parameterID == kParamAzimuthEnabled || parameterID == kParamPreciseSimulation ||
             parameterID == kParamFlattestLinear)
    {
        // Match manual editor behaviour for direct host automation: an
        // individual profile-controlled edit makes the profile Custom.
        const int currentProfile = simulationProfileParam_ != nullptr
            ? profileIndexFromRaw(simulationProfileParam_->load(std::memory_order_relaxed))
            : 3;
        if (currentProfile != 3)
        {
            juce::ScopedValueSetter<bool> guard(updatingProfileParameters_, true);
            if (auto* profile = apvts_.getParameter(kParamSimulationProfile))
                profile->setValueNotifyingHost(profile->convertTo0to1(3.0f));
        }
    }
    else
    {
        return;
    }

    // Parameter notifications are complete before taking the callback lock,
    // avoiding lock inversion with APVTS listeners. Apply the mode only once.
    const juce::ScopedLock lock(getCallbackLock());
    applyProcessingModeLocked();
}

void TapeDbAudioProcessor::applyProcessingModeLocked()
{
    const auto mode = resolveProcessingMode();

    engine_.setPreciseSimulation(mode.preciseSimulation);
    engine_.setFlattestChannelLinear(mode.flattestLinear);
    engine_.configureLatency(mode.fixedLatency, mode.wowFlutterEnabled, mode.azimuthEnabled, mode.bypass, mode.masterMode);
    const int latency = engine_.getLatencySamples();
    if (latency != lastReportedLatency_)
    {
        lastReportedLatency_ = latency;
        setLatencySamples(latency);
    }
}

const juce::String TapeDbAudioProcessor::getName() const
{
    return "cifrotronika";
}

bool TapeDbAudioProcessor::acceptsMidi() const
{
    return false;
}

bool TapeDbAudioProcessor::producesMidi() const
{
    return false;
}

bool TapeDbAudioProcessor::isMidiEffect() const
{
    return false;
}

double TapeDbAudioProcessor::getTailLengthSeconds() const
{
    const double preciseTail = currentSampleRate_ > 0.0
        ? static_cast<double>(engine_.getTailLengthSamples()) / currentSampleRate_ : 0.0;
    return std::max(0.05, preciseTail); // Includes the fixed wow & flutter delay tail.
}

int TapeDbAudioProcessor::getNumPrograms()
{
    return 1;
}

int TapeDbAudioProcessor::getCurrentProgram()
{
    return 0;
}

void TapeDbAudioProcessor::setCurrentProgram(int) {}

const juce::String TapeDbAudioProcessor::getProgramName(int)
{
    return currentPresetName_;
}

void TapeDbAudioProcessor::changeProgramName(int, const juce::String&) {}

void TapeDbAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    const juce::ScopedLock sl(getCallbackLock());

    currentSampleRate_ = sampleRate;
    currentBlockSize_ = samplesPerBlock;

    tapedb::ProcessConfig config;
    config.sampleRate = sampleRate;
    config.maxBlockSize = std::max(samplesPerBlock, 4096);
    config.numChannels = 2;

    engine_.prepare(config);

    if (currentPackage_ != nullptr)
    {
        engine_.loadPreset(*currentPackage_);
        presetLoadedFlag_.store(true, std::memory_order_release);
    }
    applyProcessingModeLocked();
}

void TapeDbAudioProcessor::releaseResources()
{
    const juce::ScopedLock sl(getCallbackLock());
    engine_.reset();
}

bool TapeDbAudioProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const
{
    const auto& mainIn = layouts.getMainInputChannelSet();
    const auto& mainOut = layouts.getMainOutputChannelSet();

    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    if (mainIn != mainOut)
        return false;

    return true;
}

void TapeDbAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& /*midiMessages*/)
{
    juce::ScopedNoDenormals noDenormals;

    const int totalSamples = buffer.getNumSamples();
    const int numChannels = buffer.getNumChannels();

    bool hostIsPlaying = false;
    bool hostIsRecording = false;
    double hostTimeSeconds = -1.0;
    if (auto* playHead = getPlayHead())
    {
        if (auto pos = playHead->getPosition())
        {
            hostIsPlaying = pos->getIsPlaying();
            hostIsRecording = pos->getIsRecording();
            if (auto tSec = pos->getTimeInSeconds())
                hostTimeSeconds = *tSec;
        }
    }

    hostPlaying_.store(hostIsPlaying, std::memory_order_relaxed);
    hostRecording_.store(hostIsRecording, std::memory_order_relaxed);

    if (totalSamples <= 0 || numChannels <= 0)
        return;

    // Fetch realtime parameters atomically. The same profile resolver drives
    // APVTS, processing and reported latency.
    const auto mode = resolveProcessingMode();
    const float inGain = (inputGainParam_ != nullptr) ? inputGainParam_->load(std::memory_order_relaxed) : 0.0f;
    const float outGain = (outputGainParam_ != nullptr) ? outputGainParam_->load(std::memory_order_relaxed) : 0.0f;
    const float dryWetVal = (dryWetParam_ != nullptr) ? (dryWetParam_->load(std::memory_order_relaxed) * 0.01f) : 1.0f;
    float noiseLevelVal = (noiseLevelParam_ != nullptr) ? (noiseLevelParam_->load(std::memory_order_relaxed) * 0.01f) : 1.0f;
    float wowFlutterDepthVal = (wowFlutterDepthParam_ != nullptr) ? wowFlutterDepthParam_->load(std::memory_order_relaxed) : 1.0f;

    // Multitrack transport playhead sync
    if (hostTimeSeconds < 0.0)
        hostTimeSeconds = freeRunningTimeSeconds_;
    freeRunningTimeSeconds_ += static_cast<double>(totalSamples) / currentSampleRate_;

    tapedb::AudioParams params;
    params.inputGainDb = inGain;
    params.outputGainDb = outGain;
    params.dryWet = dryWetVal;
    params.bypass = mode.bypass;
    params.noiseEnabled = mode.noiseEnabled;
    params.noiseLevel = noiseLevelVal;
    params.wowFlutterEnabled = mode.wowFlutterEnabled;
    params.wowFlutterDepth = wowFlutterDepthVal;
    params.transportSync = mode.transportSync;
    params.fixedLatency = mode.fixedLatency;
    params.phaseDispersion = mode.phaseDispersion;
    params.slewRateLimiter = mode.slewRateLimiter;
    params.useMeasuredVolterra = true;
    params.masterMode = mode.masterMode;
    params.azimuthEnabled = mode.azimuthEnabled;
    params.hostTimeSeconds = hostTimeSeconds;

    const int maxBlock = engine_.getMaxBlockSize();
    const auto atomicMax = [](std::atomic<float>& target, float candidate) noexcept
    {
        float current = target.load(std::memory_order_relaxed);
        while (candidate > current &&
               !target.compare_exchange_weak(current, candidate,
                                             std::memory_order_release,
                                             std::memory_order_relaxed))
        {
        }
    };

    // Process chunked blocks if DAW sends larger buffer than engine allocation
    for (int offset = 0; offset < totalSamples; offset += maxBlock)
    {
        const int chunkSize = std::min(totalSamples - offset, maxBlock);

        float* channelPointers[2] = {
            buffer.getWritePointer(0, offset),
            (numChannels > 1) ? buffer.getWritePointer(1, offset) : nullptr
        };

        engine_.process(channelPointers, numChannels, chunkSize, params);
        const auto chunkTelemetry = engine_.getTelemetry();
        atomicMax(pendingInPeakMaxL_, chunkTelemetry.inPeakL);
        atomicMax(pendingInPeakMaxR_, chunkTelemetry.inPeakR);
        atomicMax(pendingOutPeakMaxL_, chunkTelemetry.outPeakL);
        atomicMax(pendingOutPeakMaxR_, chunkTelemetry.outPeakR);
    }

    // Publish telemetry snapshot atomically for GUI
    const auto t = engine_.getTelemetry();
    meterInPeakL_.store(t.inPeakL, std::memory_order_relaxed);
    meterInPeakR_.store(t.inPeakR, std::memory_order_relaxed);
    meterOutPeakL_.store(t.outPeakL, std::memory_order_relaxed);
    meterOutPeakR_.store(t.outPeakR, std::memory_order_relaxed);
    meterInRmsL_.store(t.inRmsL, std::memory_order_relaxed);
    meterInRmsR_.store(t.inRmsR, std::memory_order_relaxed);
    meterOutRmsL_.store(t.outRmsL, std::memory_order_relaxed);
    meterOutRmsR_.store(t.outRmsR, std::memory_order_relaxed);
    meterInVuL_.store(t.inVuL, std::memory_order_relaxed);
    meterInVuR_.store(t.inVuR, std::memory_order_relaxed);
    meterInVuPeak_.store(t.inVuPeak, std::memory_order_relaxed);
    meterOutVuL_.store(t.outVuL, std::memory_order_relaxed);
    meterOutVuR_.store(t.outVuR, std::memory_order_relaxed);
    nominal0vuRmsDbfs_.store(engine_.getNominal0vuRmsDbfs(), std::memory_order_relaxed);
    meterThdPercent_.store(t.thdPercent, std::memory_order_relaxed);
}

bool TapeDbAudioProcessor::hasEditor() const
{
    return true;
}

juce::AudioProcessorEditor* TapeDbAudioProcessor::createEditor()
{
    return new TapeDbAudioProcessorEditor(*this);
}

juce::File TapeDbAudioProcessor::getTapeProfilesDirectory()
{
    auto dir = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                   .getChildFile("cifrotronika")
                   .getChildFile("TapeProfiles");
    if (!dir.exists())
        dir.createDirectory();
    return dir;
}

bool TapeDbAudioProcessor::importLicenseFile(const juce::File& file, juce::String& outError)
{
    std::string err;
    const bool ok = licenseManager_.importLicenseFile(file, err);
    if (!ok)
        outError = juce::String(err);
    else
        lastLicenseError_.clear();
    return ok;
}

bool TapeDbAudioProcessor::loadPresetFromDirectory(const juce::File& dir)
{
    const bool isTpdbFile = dir.existsAsFile() && dir.hasFileExtension("tpdb");
    if (!dir.isDirectory() && !isTpdbFile)
        return false;

    lastLicenseError_.clear();

    try
    {
        // 1. Parse and validate .tapedb bundle or encrypted .tpdb container (message thread)
        std::unique_ptr<tapedb::TapeDbPackage> newPackage;
        if (isTpdbFile)
        {
            const auto hdr = tapedb::LicenseManager::inspectTpdbHeader(dir);
            if (hdr.valid && !hdr.isFree)
            {
                std::string licErr;
                if (!licenseManager_.importEmbeddedLicenseFromTpdb(dir, licErr))
                {
                    if (!licenseManager_.isProfileUnlocked(hdr.profileId))
                        licenseManager_.reloadLicenses();
                }
            }
            newPackage = tapedb::TapeDbPackage::loadFromTpdb(dir, licenseManager_);
        }
        else
        {
            newPackage = tapedb::TapeDbPackage::loadFromDirectory(dir);
        }

        if (newPackage == nullptr)
            return false;

        // 2. Lock-free or lock-protected DSP update
        {
            const juce::ScopedLock sl(getCallbackLock());

            const bool flattestLinear = resolveProcessingMode().flattestLinear;
            engine_.loadPreset(*newPackage, flattestLinear);
            currentPackage_ = std::move(newPackage);
            applyProcessingModeLocked();
            currentPresetPath_ = dir.getFullPathName();

            const auto& prof = currentPackage_->getProfile();
            tapeSpeedIps_.store(static_cast<float>(prof.tapeSpeedIps), std::memory_order_release);
            const auto machineStr = juce::String::fromUTF8(prof.machineName.data(), static_cast<int>(prof.machineName.size()));
            const auto tapeStr = juce::String::fromUTF8(prof.tapeFormulation.data(), static_cast<int>(prof.tapeFormulation.size()));
            const auto eqStr = juce::String::fromUTF8(prof.eqStandard.data(), static_cast<int>(prof.eqStandard.size()));

            if (machineStr.isNotEmpty() && tapeStr.isNotEmpty())
            {
                currentPresetName_ = machineStr + " \xe2\x80\x94 " + tapeStr;
                machineProfileSummary_ = machineStr + " \xe2\x80\xa2 " + tapeStr;
            }
            else
            {
                currentPresetName_ = dir.getFileNameWithoutExtension().replace("_", " ");
                machineProfileSummary_ = currentPresetName_;
            }

            tapeDetailsSummary_ = juce::String::formatted(
                "Speed: %.1f ips  |  EQ: %s  |  Operating SR: %.0f Hz",
                prof.tapeSpeedIps, eqStr.toRawUTF8(), prof.operatingSampleRateHz);

            nominal0vuRmsDbfs_.store(currentPackage_->getCalibration().nominal0vuRmsDbfs, std::memory_order_release);
            presetLoadedFlag_.store(true, std::memory_order_release);
        }

        return true;
    }
    catch (const std::exception& e)
    {
        lastLicenseError_ = juce::String(e.what());
        juce::Logger::writeToLog("TapeDbAudioProcessor::loadPresetFromDirectory failed: " + lastLicenseError_);
        return false;
    }
}

juce::Array<juce::File> TapeDbAudioProcessor::getDiscoveredPresets() const
{
    juce::Array<juce::File> results;
    juce::Array<juce::File> searchDirs;

    // 0. Dedicated industry-standard Documents/cifrotronika/TapeProfiles folder
    searchDirs.add(getTapeProfilesDirectory());

    // 1. Common system presets directory:
    // Windows: C:\ProgramData\...\Presets
    // macOS: /Library/Application Support/...\Presets
    searchDirs.add(juce::File::getSpecialLocation(juce::File::commonApplicationDataDirectory)
                       .getChildFile("DakMega").getChildFile("cifrotronika").getChildFile("TapeProfiles"));
    searchDirs.add(juce::File::getSpecialLocation(juce::File::commonApplicationDataDirectory)
                       .getChildFile("DakMega").getChildFile("cifrotronika").getChildFile("Presets"));
    searchDirs.add(juce::File::getSpecialLocation(juce::File::commonApplicationDataDirectory)
                       .getChildFile("cifrotronika").getChildFile("Presets"));
#if JUCE_LINUX
    searchDirs.add(juce::File("/usr/share/DakMega/cifrotronika/TapeProfiles"));
#endif

    // 2. User AppData presets directory:
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                       .getChildFile("DakMega").getChildFile("cifrotronika").getChildFile("TapeProfiles"));
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                       .getChildFile("DakMega").getChildFile("cifrotronika").getChildFile("Presets"));
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                       .getChildFile("cifrotronika").getChildFile("Presets"));

    // 3. User Documents preset directories
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                       .getChildFile("cifrotronika").getChildFile("Presets"));

    // 4. Plugin / Application directory (for portable ZIP & bundled resources)
    {
        auto exeDir = juce::File::getSpecialLocation(juce::File::currentExecutableFile).getParentDirectory();
        searchDirs.add(exeDir.getChildFile("TapeProfiles"));
        searchDirs.add(exeDir.getChildFile("Presets"));

        auto modDir = juce::File::getSpecialLocation(juce::File::currentApplicationFile).getParentDirectory();
        for (int depth = 0; depth < 4 && modDir.exists(); ++depth)
        {
            searchDirs.add(modDir.getChildFile("TapeProfiles"));
            searchDirs.add(modDir.getChildFile("Presets"));
            searchDirs.add(modDir.getChildFile("Resources").getChildFile("TapeProfiles"));
            modDir = modDir.getParentDirectory();
        }
    }

    for (const auto& dir : searchDirs)
    {
        if (dir.isDirectory())
        {
            auto childDirs = dir.findChildFiles(juce::File::findDirectories, false, "*.tapedb");
            for (const auto& d : childDirs)
            {
                if (d.getChildFile("manifest.json").existsAsFile())
                {
                    bool alreadyFound = false;
                    for (const auto& existing : results)
                    {
                        if (existing.getFullPathName() == d.getFullPathName() ||
                            existing.getFileName() == d.getFileName())
                        {
                            alreadyFound = true;
                            break;
                        }
                    }
                    if (!alreadyFound)
                    {
                        results.add(d);
                    }
                }
            }

            auto childTpdb = dir.findChildFiles(juce::File::findFiles, false, "*.tpdb");
            for (const auto& f : childTpdb)
            {
                const auto hdr = tapedb::LicenseManager::inspectTpdbHeader(f);
                if (hdr.valid)
                {
                    const bool fUnlocked = hdr.isFree || licenseManager_.isProfileUnlocked(hdr.profileId);
                    int duplicateIdx = -1;
                    bool existingUnlocked = true;
                    for (int i = 0; i < results.size(); ++i)
                    {
                        const auto& existing = results.getReference(i);
                        if (existing.getFullPathName() == f.getFullPathName())
                        {
                            duplicateIdx = i;
                            existingUnlocked = fUnlocked;
                            break;
                        }
                        if (existing.hasFileExtension("tpdb"))
                        {
                            const auto existingHdr = tapedb::LicenseManager::inspectTpdbHeader(existing);
                            const bool sameId = existingHdr.valid && !hdr.profileId.empty() && existingHdr.profileId == hdr.profileId;
                            if (sameId || existing.getFileName() == f.getFileName())
                            {
                                duplicateIdx = i;
                                existingUnlocked = existingHdr.valid && (existingHdr.isFree || licenseManager_.isProfileUnlocked(existingHdr.profileId));
                                break;
                            }
                        }
                        else if (existing.getFileName() == f.getFileName())
                        {
                            duplicateIdx = i;
                            existingUnlocked = true;
                            break;
                        }
                    }
                    if (duplicateIdx < 0)
                    {
                        results.add(f);
                    }
                    else if (fUnlocked && !existingUnlocked)
                    {
                        // Prefer unlocked/free profile over a locked duplicate
                        results.set(duplicateIdx, f);
                    }
                }
            }
        }
    }

    return results;
}

juce::String TapeDbAudioProcessor::getEqStandard() const
{
    if (currentPackage_ == nullptr)
        return {};

    const auto& eqStandard = currentPackage_->getProfile().eqStandard;
    return juce::String::fromUTF8(eqStandard.data(), static_cast<int>(eqStandard.size()));
}

juce::String TapeDbAudioProcessor::getCurrentPresetPath() const
{
    return currentPresetPath_;
}

juce::String TapeDbAudioProcessor::getCurrentPresetName() const
{
    return currentPresetName_;
}

juce::String TapeDbAudioProcessor::getMachineProfileSummary() const
{
    return machineProfileSummary_;
}

juce::String TapeDbAudioProcessor::getTapeDetailsSummary() const
{
    return tapeDetailsSummary_;
}

void TapeDbAudioProcessor::getStateInformation(juce::MemoryBlock& destData)
{
    auto state = apvts_.copyState();
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    if (xml != nullptr)
    {
        xml->setAttribute("currentPresetPath", currentPresetPath_);
        copyXmlToBinary(*xml, destData);
    }
}

void TapeDbAudioProcessor::setStateInformation(const void* data, int sizeInBytes)
{
    std::unique_ptr<juce::XmlElement> xmlState(getXmlFromBinary(data, sizeInBytes));
    if (xmlState != nullptr && xmlState->hasTagName(apvts_.state.getType()))
    {
        juce::String savedPresetPath = xmlState->getStringAttribute("currentPresetPath");
        {
            juce::ScopedValueSetter<bool> restoreGuard(restoringState_, true);
            apvts_.replaceState(juce::ValueTree::fromXml(*xmlState));
        }

        // State recall can deliver parameters in any order. Recapture the gain
        // baseline and enforce non-custom profiles only after all values exist.
        setGainMatchActive(gainMatchParam_ != nullptr && gainMatchParam_->load(std::memory_order_relaxed) > 0.5f);
        const int profileIndex = simulationProfileParam_ != nullptr
            ? profileIndexFromRaw(simulationProfileParam_->load(std::memory_order_relaxed))
            : 3;
        {
            juce::ScopedValueSetter<bool> profileGuard(updatingProfileParameters_, true);
            applyProfileParameters(profileIndex);
        }

        {
            const juce::ScopedLock lock(getCallbackLock());
            applyProcessingModeLocked();
        }

        if (savedPresetPath.isNotEmpty())
        {
            juce::File presetDir(savedPresetPath);
            if (presetDir.isDirectory())
                loadPresetFromDirectory(presetDir);
        }
    }
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new TapeDbAudioProcessor();
}
