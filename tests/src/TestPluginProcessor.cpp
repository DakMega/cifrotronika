#include "TestHarness.hpp"
#include "PreciseTestFixture.hpp"
#include "TapeDbAudioProcessor.hpp"
#include "TapeDbAudioProcessorEditor.hpp"

#include <array>
#include <memory>
#include <vector>

namespace
{
constexpr std::array<const char*, 9> profileBoolParameterIDs = {
    TapeDbAudioProcessor::kParamNoiseEnabled,
    TapeDbAudioProcessor::kParamWowFlutterEnabled,
    TapeDbAudioProcessor::kParamTransportSync,
    TapeDbAudioProcessor::kParamFixedLatency,
    TapeDbAudioProcessor::kParamPhaseDispersion,
    TapeDbAudioProcessor::kParamSlewRateLimiter,
    TapeDbAudioProcessor::kParamAzimuthEnabled,
    TapeDbAudioProcessor::kParamPreciseSimulation,
    TapeDbAudioProcessor::kParamFlattestLinear
};

using BoolMatrix = std::array<bool, profileBoolParameterIDs.size()>;
constexpr BoolMatrix preciseMatrix = {true, true, true, true, true, true, true, true, false};
constexpr BoolMatrix masterMatrix = {false, false, true, true, false, false, false, false, true};
constexpr BoolMatrix minimumDelayMatrix = {false, false, false, false, false, false, false, false, true};
constexpr BoolMatrix customMatrix = {true, false, false, true, false, true, false, true, false};

class ParameterListenerProbe final : public juce::AudioProcessorValueTreeState::Listener
{
public:
    explicit ParameterListenerProbe(const char* id) : watchedID(id) {}

    void parameterChanged(const juce::String& parameterID, float value) override
    {
        if (parameterID == watchedID)
        {
            lastValue = value;
            ++changeCount;
        }
    }

    juce::String watchedID;
    int changeCount{0};
    float lastValue{0.0f};
};

class TestPlayHead final : public juce::AudioPlayHead
{
public:
    juce::Optional<juce::AudioPlayHead::PositionInfo> getPosition() const override
    {
        return position;
    }

    juce::Optional<juce::AudioPlayHead::PositionInfo> position;
};

bool setProfile(TapeDbAudioProcessor& processor, int index)
{
    auto* profile = dynamic_cast<juce::AudioParameterChoice*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSimulationProfile));
    if (profile == nullptr)
        return false;

    profile->setValueNotifyingHost(profile->convertTo0to1(static_cast<float>(index)));
    return true;
}

bool setFloatParameter(TapeDbAudioProcessor& processor, const char* id, float value)
{
    auto* parameter = processor.getAPVTS().getParameter(id);
    if (parameter == nullptr)
        return false;

    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    return true;
}

bool setBoolParameter(TapeDbAudioProcessor& processor, const char* id, bool value)
{
    auto* parameter = processor.getAPVTS().getParameter(id);
    if (parameter == nullptr)
        return false;

    parameter->setValueNotifyingHost(value ? 1.0f : 0.0f);
    return true;
}

void expectProfileMatrix(tapedb::test::TestContext& _ctx, TapeDbAudioProcessor& processor,
                         int expectedProfile, const BoolMatrix& expected)
{
    auto* profile = dynamic_cast<juce::AudioParameterChoice*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSimulationProfile));
    EXPECT_TRUE(profile != nullptr);
    if (profile == nullptr)
        return;

    EXPECT_EQ(profile->getIndex(), expectedProfile);
    for (size_t i = 0; i < profileBoolParameterIDs.size(); ++i)
    {
        auto* parameter = processor.getAPVTS().getParameter(profileBoolParameterIDs[i]);
        EXPECT_TRUE(parameter != nullptr);
        if (parameter != nullptr)
            EXPECT_EQ(parameter->getValue() > 0.5f, expected[i]);
    }
}

void collectToggleButtons(juce::Component* component, std::vector<juce::ToggleButton*>& toggles)
{
    for (auto* child : component->getChildren())
    {
        if (auto* toggle = dynamic_cast<juce::ToggleButton*>(child))
            toggles.push_back(toggle);
        collectToggleButtons(child, toggles);
    }
}

void processShortBlock(TapeDbAudioProcessor& processor)
{
    juce::AudioBuffer<float> buffer(1, 16);
    buffer.clear();
    juce::MidiBuffer midi;
    processor.processBlock(buffer, midi);
}
} // namespace

TEST_CASE(PluginProcessor, PreciseParameterAutomationAndFixedLatency)
{
    using tapedb::test::PrecisePackageOptions;
    using tapedb::test::makePrecisePackage;
    using tapedb::test::pureDelayResponse;

    PrecisePackageOptions options;
    options.levels = {0.0f};
    options.response = [](int channel, int, int bin) {
        return pureDelayResponse(channel, 0, bin, 64, 48000, channel == 0 ? 4.0f : 9.0f);
    };
    auto package = makePrecisePackage(options);

    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    EXPECT_TRUE(processor.loadPresetFromDirectory(package.directory));

    auto* precise = dynamic_cast<juce::AudioParameterBool*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamPreciseSimulation));
    auto* profile = dynamic_cast<juce::AudioParameterChoice*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSimulationProfile));
    EXPECT_TRUE(precise != nullptr);
    EXPECT_TRUE(profile != nullptr);
    if (precise == nullptr || profile == nullptr)
        return;
    EXPECT_TRUE(precise->isAutomatable());
    EXPECT_TRUE(precise->get());

    profile->setValueNotifyingHost(profile->convertTo0to1(3.0f)); // Custom
    precise->setValueNotifyingHost(0.0f);
    const int legacyLatency = processor.getLatencySamples();
    EXPECT_EQ(legacyLatency, 0);

    precise->setValueNotifyingHost(1.0f);
    const int preciseLatency = processor.getLatencySamples();
    EXPECT_EQ(preciseLatency, 265);

    auto* bypass = dynamic_cast<juce::AudioParameterBool*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamBypass));
    EXPECT_TRUE(bypass != nullptr);
    if (bypass != nullptr)
    {
        for (bool bypassed : {false, true, false})
        {
            bypass->setValueNotifyingHost(bypassed ? 1.0f : 0.0f);
            juce::AudioBuffer<float> buffer(2, 512);
            buffer.clear();
            buffer.setSample(0, 0, 1.0f);
            buffer.setSample(1, 0, 1.0f);
            juce::MidiBuffer midi;
            processor.processBlock(buffer, midi);
            EXPECT_EQ(processor.getLatencySamples(), preciseLatency);
        }
    }

    precise->setValueNotifyingHost(0.0f);
    EXPECT_EQ(processor.getLatencySamples(), legacyLatency);

    auto* dispersion = dynamic_cast<juce::AudioParameterBool*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamPhaseDispersion));
    auto* slew = dynamic_cast<juce::AudioParameterBool*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSlewRateLimiter));
    EXPECT_TRUE(dispersion != nullptr);
    EXPECT_TRUE(slew != nullptr);
    if (dispersion != nullptr && slew != nullptr)
    {
        dispersion->setValueNotifyingHost(1.0f);
        slew->setValueNotifyingHost(1.0f);
        profile->setValueNotifyingHost(profile->convertTo0to1(1.0f)); // Perfect Master
        EXPECT_FALSE(dispersion->get());
        EXPECT_FALSE(slew->get());
    }

    processor.releaseResources();
}

TEST_CASE(PluginProcessor, HostProfileAutomationControlsPreciseSimulationAndLatency)
{
    using tapedb::test::PrecisePackageOptions;
    using tapedb::test::makePrecisePackage;
    using tapedb::test::pureDelayResponse;

    PrecisePackageOptions options;
    options.levels = {0.0f};
    options.response = [](int channel, int, int bin) {
        return pureDelayResponse(channel, 0, bin, 64, 48000, channel == 0 ? 4.0f : 9.0f);
    };
    auto package = makePrecisePackage(options);

    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 128);
    EXPECT_TRUE(processor.loadPresetFromDirectory(package.directory));

    auto* precise = dynamic_cast<juce::AudioParameterBool*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamPreciseSimulation));
    EXPECT_TRUE(precise != nullptr);
    if (precise == nullptr)
        return;

    EXPECT_TRUE(precise->get());
    const int preciseLatency = processor.getLatencySamples();
    EXPECT_EQ(preciseLatency, 265);

    ParameterListenerProbe preciseProbe(TapeDbAudioProcessor::kParamPreciseSimulation);
    processor.getAPVTS().addParameterListener(TapeDbAudioProcessor::kParamPreciseSimulation, &preciseProbe);

    EXPECT_TRUE(setProfile(processor, 1));
    EXPECT_FALSE(precise->get());
    EXPECT_EQ(preciseProbe.changeCount, 1);
    EXPECT_EQ(preciseProbe.lastValue, 0.0f);
    EXPECT_EQ(processor.getLatencySamples(), 0);

    EXPECT_TRUE(setProfile(processor, 2));
    EXPECT_FALSE(precise->get());
    EXPECT_EQ(processor.getLatencySamples(), 0);

    EXPECT_TRUE(setProfile(processor, 0));
    EXPECT_TRUE(precise->get());
    EXPECT_EQ(preciseProbe.changeCount, 2);
    EXPECT_EQ(preciseProbe.lastValue, 1.0f);
    EXPECT_EQ(processor.getLatencySamples(), preciseLatency);

    processor.getAPVTS().removeParameterListener(TapeDbAudioProcessor::kParamPreciseSimulation, &preciseProbe);
    processor.releaseResources();
}

TEST_CASE(PluginProcessor, SimulationProfilesPublishAuthoritativeBooleanMatrix)
{
    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 64);

    expectProfileMatrix(_ctx, processor, 0, preciseMatrix);

    EXPECT_TRUE(setProfile(processor, 3));
    for (size_t i = 0; i < profileBoolParameterIDs.size(); ++i)
        EXPECT_TRUE(setBoolParameter(processor, profileBoolParameterIDs[i], customMatrix[i]));
    expectProfileMatrix(_ctx, processor, 3, customMatrix);

    EXPECT_TRUE(setProfile(processor, 0));
    expectProfileMatrix(_ctx, processor, 0, preciseMatrix);

    EXPECT_TRUE(setProfile(processor, 1));
    expectProfileMatrix(_ctx, processor, 1, masterMatrix);

    EXPECT_TRUE(setProfile(processor, 2));
    expectProfileMatrix(_ctx, processor, 2, minimumDelayMatrix);

    // Direct automation of an individual profile control behaves like the UI:
    // it selects Custom without rewriting the remaining controls.
    EXPECT_TRUE(setBoolParameter(processor, TapeDbAudioProcessor::kParamPreciseSimulation, true));
    auto customAfterAutomation = minimumDelayMatrix;
    customAfterAutomation[7] = true;
    expectProfileMatrix(_ctx, processor, 3, customAfterAutomation);

    processor.releaseResources();
}

TEST_CASE(PluginProcessor, GainMatchPreservesAutomatedGainSumAndClamps)
{
    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 64);

    auto* input = dynamic_cast<juce::AudioParameterFloat*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamInputGain));
    auto* output = dynamic_cast<juce::AudioParameterFloat*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamOutputGain));
    auto* gainMatch = dynamic_cast<juce::AudioParameterBool*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamGainMatch));
    EXPECT_TRUE(input != nullptr);
    EXPECT_TRUE(output != nullptr);
    EXPECT_TRUE(gainMatch != nullptr);
    if (input == nullptr || output == nullptr || gainMatch == nullptr)
        return;

    EXPECT_EQ(input->getNormalisableRange().start, -24.0f);
    EXPECT_EQ(input->getNormalisableRange().end, 24.0f);
    EXPECT_EQ(output->getNormalisableRange().start, -24.0f);
    EXPECT_EQ(output->getNormalisableRange().end, 24.0f);

    EXPECT_TRUE(setFloatParameter(processor, TapeDbAudioProcessor::kParamInputGain, 4.0f));
    EXPECT_TRUE(setFloatParameter(processor, TapeDbAudioProcessor::kParamOutputGain, -1.0f));
    gainMatch->setValueNotifyingHost(1.0f);
    EXPECT_TRUE(gainMatch->get());
    EXPECT_NEAR(input->get() + output->get(), 3.0f, 0.001f);

    // Unidirectional Gain Match (web stand): Input Gain adjusts Output Gain
    // while Output Gain leaves Input Gain untouched and updates the new ratio.
    input->setValueNotifyingHost(input->convertTo0to1(7.0f));
    EXPECT_NEAR(output->get(), -4.0f, 0.001f);
    EXPECT_NEAR(input->get() + output->get(), 3.0f, 0.001f);

    output->setValueNotifyingHost(output->convertTo0to1(6.0f));
    EXPECT_NEAR(input->get(), 7.0f, 0.001f);
    EXPECT_NEAR(output->get(), 6.0f, 0.001f);

    // Moving Input Gain after Output Gain changed must preserve the new 13.0 dB offset
    input->setValueNotifyingHost(input->convertTo0to1(9.0f));
    EXPECT_NEAR(output->get(), 4.0f, 0.001f);
    EXPECT_NEAR(input->get() + output->get(), 13.0f, 0.001f);

    gainMatch->setValueNotifyingHost(0.0f);
    EXPECT_FALSE(gainMatch->get());
    EXPECT_TRUE(setFloatParameter(processor, TapeDbAudioProcessor::kParamInputGain, 0.0f));
    EXPECT_TRUE(setFloatParameter(processor, TapeDbAudioProcessor::kParamOutputGain, -3.0f));
    gainMatch->setValueNotifyingHost(1.0f);

    input->setValueNotifyingHost(input->convertTo0to1(24.0f));
    EXPECT_NEAR(output->get(), -24.0f, 0.001f);
    EXPECT_NEAR(input->get() + output->get(), 0.0f, 0.001f);

    output->setValueNotifyingHost(output->convertTo0to1(24.0f));
    EXPECT_NEAR(input->get(), 24.0f, 0.001f);
    EXPECT_NEAR(output->get(), 24.0f, 0.001f);

    gainMatch->setValueNotifyingHost(0.0f);
    const float unmatchedOutput = output->get();
    input->setValueNotifyingHost(input->convertTo0to1(10.0f));
    EXPECT_EQ(output->get(), unmatchedOutput);
    const float unmatchedInput = input->get();
    output->setValueNotifyingHost(output->convertTo0to1(9.0f));
    EXPECT_EQ(input->get(), unmatchedInput);

    processor.releaseResources();
}

TEST_CASE(PluginProcessor, StateRestorePreservesParametersPresetPathAndGainBaseline)
{
    using tapedb::test::PrecisePackageOptions;
    using tapedb::test::makePrecisePackage;

    PrecisePackageOptions options;
    options.levels = {0.0f};
    options.includePhase = false;
    auto package = makePrecisePackage(options);

    auto manifestFile = package.directory.getChildFile("manifest.json");
    auto manifest = juce::JSON::parse(manifestFile);
    if (auto* device = dynamic_cast<juce::DynamicObject*>(manifest["device_profile"].getObject()))
    {
        device->setProperty("tape_speed_ips", 7.5);
        device->setProperty("eq_standard", "IEC");
    }
    manifestFile.replaceWithText(juce::JSON::toString(manifest));

    TapeDbAudioProcessor source;
    source.prepareToPlay(48000.0, 64);
    EXPECT_TRUE(source.loadPresetFromDirectory(package.directory));
    EXPECT_NEAR(source.getTapeSpeedIps(), 7.5f, 0.0001f);
    EXPECT_NEAR(source.getTapeSpeedCmS(), 19.05f, 0.0001f);
    EXPECT_EQ(source.getEqStandard(), juce::String("IEC"));

    EXPECT_TRUE(setProfile(source, 3));
    for (size_t i = 0; i < profileBoolParameterIDs.size(); ++i)
        EXPECT_TRUE(setBoolParameter(source, profileBoolParameterIDs[i], customMatrix[i]));
    EXPECT_TRUE(setFloatParameter(source, TapeDbAudioProcessor::kParamInputGain, 3.5f));
    EXPECT_TRUE(setFloatParameter(source, TapeDbAudioProcessor::kParamOutputGain, -2.0f));
    EXPECT_TRUE(setBoolParameter(source, TapeDbAudioProcessor::kParamGainMatch, true));

    juce::MemoryBlock state;
    source.getStateInformation(state);
    EXPECT_TRUE(state.getSize() > 0);

    TapeDbAudioProcessor restored;
    restored.prepareToPlay(48000.0, 64);
    restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

    EXPECT_EQ(restored.getCurrentPresetPath(), package.directory.getFullPathName());
    EXPECT_TRUE(restored.isPresetLoaded());
    EXPECT_NEAR(restored.getTapeSpeedIps(), 7.5f, 0.0001f);
    EXPECT_NEAR(restored.getTapeSpeedCmS(), 19.05f, 0.0001f);
    EXPECT_EQ(restored.getEqStandard(), juce::String("IEC"));
    expectProfileMatrix(_ctx, restored, 3, customMatrix);

    for (const char* id : {TapeDbAudioProcessor::kParamInputGain, TapeDbAudioProcessor::kParamOutputGain,
                           TapeDbAudioProcessor::kParamGainMatch})
    {
        auto* expected = source.getAPVTS().getParameter(id);
        auto* actual = restored.getAPVTS().getParameter(id);
        EXPECT_TRUE(expected != nullptr);
        EXPECT_TRUE(actual != nullptr);
        if (expected != nullptr && actual != nullptr)
            EXPECT_NEAR(expected->getValue(), actual->getValue(), 0.0001f);
    }

    auto* restoredInput = dynamic_cast<juce::AudioParameterFloat*>(
        restored.getAPVTS().getParameter(TapeDbAudioProcessor::kParamInputGain));
    auto* restoredOutput = dynamic_cast<juce::AudioParameterFloat*>(
        restored.getAPVTS().getParameter(TapeDbAudioProcessor::kParamOutputGain));
    EXPECT_TRUE(restoredInput != nullptr);
    EXPECT_TRUE(restoredOutput != nullptr);
    if (restoredInput != nullptr && restoredOutput != nullptr)
    {
        restoredInput->setValueNotifyingHost(restoredInput->convertTo0to1(5.5f));
        EXPECT_NEAR(restoredOutput->get(), -4.0f, 0.001f);
        EXPECT_NEAR(restoredInput->get() + restoredOutput->get(), 1.5f, 0.001f);
    }

    source.releaseResources();
    restored.releaseResources();
}

TEST_CASE(PluginProcessor, NoPresetMetadataAndTransportDefaultsAreHonest)
{
    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 64);

    EXPECT_FALSE(processor.isHostPlaying());
    EXPECT_FALSE(processor.isHostRecording());
    processShortBlock(processor);
    EXPECT_FALSE(processor.isHostPlaying());
    EXPECT_FALSE(processor.isHostRecording());

    if (!processor.isPresetLoaded())
    {
        EXPECT_EQ(processor.getTapeSpeedIps(), 0.0f);
        EXPECT_EQ(processor.getTapeSpeedCmS(), 0.0f);
        EXPECT_TRUE(processor.getEqStandard().isEmpty());
        EXPECT_TRUE(processor.getCurrentPresetPath().isEmpty());
    }
    else
    {
        // Default discovery may legitimately find a real package on a user's
        // machine. In that case the getters must describe that package, not a
        // hardcoded prototype fallback.
        EXPECT_NEAR(processor.getTapeSpeedCmS(), 2.54f * processor.getTapeSpeedIps(), 0.0001f);
        EXPECT_FALSE(processor.getEqStandard().isEmpty());
    }

    processor.releaseResources();
}

TEST_CASE(PluginProcessor, HostTransportGettersFollowRealPlayhead)
{
    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 64);
    TestPlayHead playHead;
    processor.setPlayHead(&playHead);

    auto position = juce::AudioPlayHead::PositionInfo{};
    position.setTimeInSeconds(12.5);
    position.setIsPlaying(true);
    playHead.position = position;
    processShortBlock(processor);
    EXPECT_TRUE(processor.isHostPlaying());
    EXPECT_FALSE(processor.isHostRecording());

    position.setIsRecording(true);
    playHead.position = position;
    processShortBlock(processor);
    EXPECT_TRUE(processor.isHostPlaying());
    EXPECT_TRUE(processor.isHostRecording());

    playHead.position = {};
    processShortBlock(processor);
    EXPECT_FALSE(processor.isHostPlaying());
    EXPECT_FALSE(processor.isHostRecording());

    position.setIsPlaying(true);
    position.setIsRecording(true);
    playHead.position = position;
    processShortBlock(processor);
    processor.setPlayHead(nullptr);
    processShortBlock(processor);
    EXPECT_FALSE(processor.isHostPlaying());
    EXPECT_FALSE(processor.isHostRecording());

    processor.releaseResources();
}

TEST_CASE(PluginProcessor, ManualTogglesSwitchProfileToCustom)
{
    juce::ScopedJuceInitialiser_GUI gui;
    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 64);
    std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());

    auto* profile = dynamic_cast<juce::AudioParameterChoice*>(
        processor.getAPVTS().getParameter(TapeDbAudioProcessor::kParamSimulationProfile));
    EXPECT_TRUE(profile != nullptr);
    if (profile == nullptr)
        return;

    constexpr std::array<const char*, 10> expectedToggleIDs = {
        TapeDbAudioProcessor::kParamBypass,
        TapeDbAudioProcessor::kParamGainMatch,
        TapeDbAudioProcessor::kParamNoiseEnabled,
        TapeDbAudioProcessor::kParamWowFlutterEnabled,
        TapeDbAudioProcessor::kParamTransportSync,
        TapeDbAudioProcessor::kParamFixedLatency,
        TapeDbAudioProcessor::kParamPhaseDispersion,
        TapeDbAudioProcessor::kParamSlewRateLimiter,
        TapeDbAudioProcessor::kParamAzimuthEnabled,
        TapeDbAudioProcessor::kParamFlattestLinear
    };

    std::vector<juce::ToggleButton*> toggles;
    collectToggleButtons(editor.get(), toggles);
    EXPECT_EQ(toggles.size(), expectedToggleIDs.size());

    for (const char* id : expectedToggleIDs)
    {
        int matchingCount = 0;
        for (auto* toggle : toggles)
        {
            if (toggle->getComponentID() == id)
                ++matchingCount;
        }
        EXPECT_EQ(matchingCount, 1);
    }

    for (const char* id : expectedToggleIDs)
    {
        juce::ToggleButton* matchingToggle = nullptr;
        for (auto* toggle : toggles)
        {
            if (toggle->getComponentID() == id)
                matchingToggle = toggle;
        }

        if (matchingToggle == nullptr)
            continue;

        const bool affectsProfile = juce::String(id) != TapeDbAudioProcessor::kParamBypass
                                 && juce::String(id) != TapeDbAudioProcessor::kParamGainMatch;
        auto* parameter = processor.getAPVTS().getParameter(id);
        EXPECT_TRUE(parameter != nullptr);
        if (parameter == nullptr)
            continue;

        EXPECT_TRUE(setProfile(processor, 1)); // Perfect Master
        const bool automatedState = !(parameter->getValue() > 0.5f);
        parameter->setValueNotifyingHost(parameter->convertTo0to1(automatedState ? 1.0f : 0.0f));
        EXPECT_EQ(matchingToggle->getToggleState(), automatedState);
        EXPECT_EQ(profile->getIndex(), affectsProfile ? 3 : 1);

        EXPECT_TRUE(setProfile(processor, 1));
        matchingToggle->setToggleState(!matchingToggle->getToggleState(), juce::sendNotificationSync);
        EXPECT_EQ(matchingToggle->getToggleState(), parameter->getValue() > 0.5f);
        EXPECT_EQ(profile->getIndex(), affectsProfile ? 3 : 1);
    }

    editor.reset();
    processor.releaseResources();
}

TEST_CASE(PluginProcessor, ConsumeLatchedInPeakCapturesSingleBlockTransient)
{
    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 256);

    juce::AudioBuffer<float> buffer(2, 256);
    juce::MidiBuffer midi;

    buffer.clear();
    buffer.setSample(0, 128, 1.0f);
    buffer.setSample(1, 200, 1.0f);
    processor.processBlock(buffer, midi);

    // Three subsequent silent blocks before UI polling occurs
    for (int i = 0; i < 3; ++i)
    {
        buffer.clear();
        processor.processBlock(buffer, midi);
    }

    EXPECT_TRUE(processor.consumeLatchedInPeakL() >= -0.05f);
    EXPECT_TRUE(processor.consumeLatchedInPeakR() >= -0.05f);
    EXPECT_TRUE(processor.consumeLatchedInPeakL() < -60.0f);
    EXPECT_TRUE(processor.consumeLatchedInPeakR() < -60.0f);

    processor.releaseResources();
}

TEST_CASE(PluginProcessor, ReloadPresetInPerfectMasterThenEnableNoisePreservesRightChannel)
{
    auto package = tapedb::test::makePrecisePackage();

    TapeDbAudioProcessor processor;
    processor.prepareToPlay(48000.0, 512);
    EXPECT_TRUE(processor.loadPresetFromDirectory(package.directory));
    EXPECT_TRUE(setProfile(processor, 1)); // Perfect Master (masterMode = true)

    juce::AudioBuffer<float> buffer(2, 512);
    juce::MidiBuffer midi;
    for (int b = 0; b < 4; ++b)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(b * 512 + i) / 48000.0f);
            buffer.setSample(0, i, s);
            buffer.setSample(1, i, s);
        }
        processor.processBlock(buffer, midi);
    }

    // Reloading preset while masterMode is active, then enabling noise (Custom mode)
    EXPECT_TRUE(processor.loadPresetFromDirectory(package.directory));
    EXPECT_TRUE(setBoolParameter(processor, TapeDbAudioProcessor::kParamNoiseEnabled, true));

    for (int b = 0; b < 16; ++b)
    {
        for (int i = 0; i < 512; ++i)
        {
            const float s = 0.25f * std::sin(2.0f * 3.14159265f * 440.0f * static_cast<float>(b * 512 + i) / 48000.0f);
            buffer.setSample(0, i, s);
            buffer.setSample(1, i, s);
        }
        processor.processBlock(buffer, midi);
    }

    double sumSqL = 0.0;
    double sumSqR = 0.0;
    for (int i = 0; i < 512; ++i)
    {
        sumSqL += static_cast<double>(buffer.getSample(0, i)) * buffer.getSample(0, i);
        sumSqR += static_cast<double>(buffer.getSample(1, i)) * buffer.getSample(1, i);
    }
    const double rmsL = std::sqrt(sumSqL / 512.0);
    const double rmsR = std::sqrt(sumSqR / 512.0);
    EXPECT_TRUE(rmsL > 0.10);
    EXPECT_TRUE(rmsR > 0.10);

    processor.releaseResources();
}
