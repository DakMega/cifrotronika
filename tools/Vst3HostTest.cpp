#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <numbers>
#include <stdexcept>
#include <string>

#if ! JUCE_PLUGINHOST_VST3
#error "Vst3HostTest requires the host target to define JUCE_PLUGINHOST_VST3=1"
#endif

namespace
{
constexpr double kSampleRate = 48000.0;
constexpr int kBlockSize = 512;
constexpr double kInputAmplitude = 0.251188643150958;

const std::array<const char*, 17> kRequiredParameterIDs
{
    "inputGain", "outputGain", "bypass", "dryWet", "noiseEnabled", "noiseLevel",
    "wowFlutterEnabled", "wowFlutterDepth", "transportSync", "gainMatch", "fixedLatency",
    "phaseDispersion", "slewRateLimiter", "azimuthEnabled", "simulationProfile",
    "preciseSimulation", "flattestLinear"
};

const std::map<std::string, const char*> kParameterNames
{
    { "inputGain", "Input Gain" },
    { "outputGain", "Output Gain" },
    { "bypass", "Bypass" },
    { "dryWet", "Dry / Wet" },
    { "noiseEnabled", "Tape Noise" },
    { "noiseLevel", "Noise Level" },
    { "wowFlutterEnabled", "Wow & Flutter" },
    { "wowFlutterDepth", "W&F Depth" },
    { "transportSync", "Multitrack Sync" },
    { "gainMatch", "Gain Match" },
    { "fixedLatency", "Fixed Latency" },
    { "phaseDispersion", "Phase Dispersion" },
    { "slewRateLimiter", "Slew Rate Limiter" },
    { "azimuthEnabled", "Head Azimuth" },
    { "simulationProfile", "Simulation Profile" },
    { "preciseSimulation", "Precise Simulation" },
    { "flattestLinear", "Flattest Channel Linear" }
};

using ParameterMap = std::map<juce::String, juce::AudioProcessorParameter*>;

juce::String parameterNameForID(const char* id)
{
    const auto it = kParameterNames.find(std::string(id));
    return it == kParameterNames.end() ? juce::String{} : juce::String(it->second);
}

struct AudioMetrics
{
    double peak { 0.0 };
    double rms { 0.0 };
    std::int64_t measuredFrames { 0 };
    std::int64_t processedFrames { 0 };
};

void require(bool condition, const std::string& check, const std::string& detail = {})
{
    if (! condition)
        throw std::runtime_error(check + (detail.empty() ? std::string{} : ": " + detail));
}

void pumpMessages()
{
    // The host target defines JUCE_MODAL_LOOPS_PERMITTED=1.
    juce::MessageManager::getInstance()->runDispatchLoopUntil(50);
}

ParameterMap validateParameters(juce::AudioPluginInstance& instance)
{
    require(instance.getParameters().size() >= 17,
            "parameter count",
            "expected at least 17, found " + std::to_string(instance.getParameters().size()));

    ParameterMap parameters;

    for (auto* parameter : instance.getParameters())
    {
        require(parameter != nullptr, "parameter enumeration", "null parameter");
        const auto name = parameter->getName(64);
        std::cout << "Parameter " << parameter->getParameterIndex() << ": " << name << '\n';
        require(name.isNotEmpty(), "parameter name", "empty name at index " + std::to_string(parameter->getParameterIndex()));
        const auto inserted = parameters.emplace(name, parameter).second;
        require(inserted || name == "Bypass", "duplicate parameter name", name.toStdString());
    }

    for (const auto* id : kRequiredParameterIDs)
    {
        const auto it = parameters.find(parameterNameForID(id));
        require(it != parameters.end(),
                "required parameter",
                std::string("missing '") + id + "'");
        require(it->second->isAutomatable(),
                "parameter automation",
                std::string("'") + id + "' is not automatable");
    }

    return parameters;
}

juce::AudioProcessorParameter* getParameter(const ParameterMap& parameters,
                                            const char* id,
                                            const std::string& check)
{
    const auto it = parameters.find(parameterNameForID(id));
    require(it != parameters.end(), check, std::string("missing parameter '") + id + "'");
    return it->second;
}

void setFloatDb(const ParameterMap& parameters, const char* id, double db)
{
    const std::string check = std::string("set parameter '") + id + "'";
    auto* parameter = getParameter(parameters, id, check);
    const auto normalized = juce::jlimit(0.0, 1.0, (db + 24.0) / 48.0);
    parameter->setValueNotifyingHost(static_cast<float>(normalized));
}

double getFloatDb(const ParameterMap& parameters, const char* id)
{
    auto* parameter = getParameter(parameters, id, std::string("read parameter '") + id + "'");
    return -24.0 + 48.0 * static_cast<double>(parameter->getValue());
}

void setBool(const ParameterMap& parameters, const char* id, bool value)
{
    const std::string check = std::string("set parameter '") + id + "'";
    auto* parameter = getParameter(parameters, id, check);
    parameter->setValueNotifyingHost(value ? 1.0f : 0.0f);
    require((parameter->getValue() >= 0.5f) == value, check, "host value did not update");
}

void fillAndProcessBlock(juce::AudioPluginInstance& instance,
                         juce::AudioBuffer<float>& buffer,
                         juce::MidiBuffer& midi,
                         double& phase,
                         std::int64_t firstOutputFrame,
                         const std::string& check)
{
    constexpr double twoPi = 2.0 * std::numbers::pi_v<double>;
    constexpr double phaseIncrement = twoPi * 1000.0 / kSampleRate;

    for (int sample = 0; sample < kBlockSize; ++sample)
    {
        const auto value = static_cast<float>(kInputAmplitude * std::sin(phase));
        buffer.setSample(0, sample, value);
        buffer.setSample(1, sample, value);
        phase += phaseIncrement;
        if (phase >= twoPi)
            phase -= twoPi;
    }

    midi.clear();
    instance.processBlock(buffer, midi);

    for (int channel = 0; channel < 2; ++channel)
    {
        for (int sample = 0; sample < kBlockSize; ++sample)
        {
            if (! std::isfinite(static_cast<double>(buffer.getSample(channel, sample))))
            {
                throw std::runtime_error(check + ": non-finite output at frame "
                                         + std::to_string(firstOutputFrame + sample)
                                         + ", channel " + std::to_string(channel));
            }
        }
    }
}

void processBlocks(juce::AudioPluginInstance& instance,
                   double& phase,
                   int numBlocks,
                   const std::string& check)
{
    require(numBlocks >= 0, check, "negative block count");
    juce::AudioBuffer<float> buffer(2, kBlockSize);
    juce::MidiBuffer midi;

    for (int block = 0; block < numBlocks; ++block)
        fillAndProcessBlock(instance, buffer, midi, phase,
                            static_cast<std::int64_t>(block) * kBlockSize, check);
}

AudioMetrics measureAudio(juce::AudioPluginInstance& instance,
                          double& phase,
                          std::int64_t warmupFrames,
                          std::int64_t requiredMeasuredFrames,
                          const std::string& label)
{
    require(warmupFrames >= 0, label + " warm-up", "negative warm-up length");
    require(requiredMeasuredFrames >= 48000, label + " measurement", "less than 48000 frames requested");

    const auto warmupBlocks = static_cast<int>((warmupFrames + kBlockSize - 1) / kBlockSize);
    const auto measurementBlocks = static_cast<int>((requiredMeasuredFrames + kBlockSize - 1) / kBlockSize);
    const auto totalBlocks = warmupBlocks + measurementBlocks;

    juce::AudioBuffer<float> buffer(2, kBlockSize);
    juce::MidiBuffer midi;
    AudioMetrics metrics;
    double sumSquares = 0.0;
    std::int64_t producedFrames = 0;
    const auto finiteCheck = label + " finite output";

    for (int block = 0; block < totalBlocks; ++block)
    {
        fillAndProcessBlock(instance, buffer, midi, phase, producedFrames, finiteCheck);
        producedFrames += kBlockSize;

        if (producedFrames <= warmupFrames)
            continue;

        const auto framesToMeasure = std::min<std::int64_t>(kBlockSize, producedFrames - warmupFrames);
        for (std::int64_t frame = 0; frame < framesToMeasure; ++frame)
        {
            for (int channel = 0; channel < 2; ++channel)
            {
                const auto sample = static_cast<double>(buffer.getSample(channel, static_cast<int>(frame)));
                metrics.peak = std::max(metrics.peak, std::abs(sample));
                sumSquares += sample * sample;
            }
        }
        metrics.measuredFrames += framesToMeasure;
    }

    metrics.processedFrames = producedFrames;
    require(metrics.measuredFrames >= requiredMeasuredFrames,
            label + " measurement length",
            "insufficient measured frames");
    require(metrics.peak > 0.001,
            label + " peak",
            "measured " + std::to_string(metrics.peak));
    require(std::isfinite(metrics.rms = std::sqrt(sumSquares / static_cast<double>(metrics.measuredFrames * 2)))
                && metrics.rms > 0.001,
            label + " RMS",
            "measured " + std::to_string(metrics.rms));

    const auto peakDbfs = 20.0 * std::log10(metrics.peak);
    const auto rmsDbfs = 20.0 * std::log10(metrics.rms);
    std::cout << label << ": processed=" << metrics.processedFrames
              << " frames, measured=" << metrics.measuredFrames
              << " stereo frames, peak=" << metrics.peak
              << " (" << peakDbfs << " dBFS), RMS=" << metrics.rms
              << " (" << rmsDbfs << " dBFS)\n";
    return metrics;
}

void validateHostEditor(juce::AudioPluginInstance& instance)
{
    std::unique_ptr<juce::AudioProcessorEditor> editor(instance.createEditorAndMakeActive());
    require(editor != nullptr, "create VST3 editor view", "createEditorAndMakeActive() returned null");
    pumpMessages();
    require(editor->getWidth() > 0 && editor->getHeight() > 0,
            "VST3 editor view size",
            "native editor wrapper has an empty size");
    std::cout << "VST3 editor: native view created ("
              << editor->getWidth() << "x" << editor->getHeight()
              << "); internal controls are covered by TapeDbPluginTests.\n";
}

int runValidation(juce::AudioPluginFormatManager& formats,
                  const juce::File& bundle,
                  const juce::File& outputDirectory)
{
    std::unique_ptr<juce::AudioPluginInstance> instance;
    AudioMetrics normalMetrics;

    try
    {
        if (! outputDirectory.exists())
        {
            const auto result = outputDirectory.createDirectory();
            require(result.wasOk(), "create output directory", result.getErrorMessage().toStdString());
        }
        require(outputDirectory.isDirectory(), "output directory", outputDirectory.getFullPathName().toStdString());
        require(bundle.exists() && bundle.isDirectory(),
                "VST3 bundle path",
                bundle.getFullPathName().toStdString());

        require(formats.getNumFormats() == 1,
                "VST3 format registration",
                "expected exactly one registered format");
        auto* format = dynamic_cast<juce::VST3PluginFormat*>(formats.getFormat(0));
        require(format != nullptr,
                "VST3 format registration",
                "the added format is not a VST3PluginFormat");

        juce::OwnedArray<juce::PluginDescription> descriptions;
        format->findAllTypesForFile(descriptions, bundle.getFullPathName());
        require(descriptions.size() > 0,
                "VST3 scan",
                "findAllTypesForFile returned no descriptions for " + bundle.getFullPathName().toStdString());

        const juce::PluginDescription* selected = nullptr;
        for (auto* description : descriptions)
        {
            if (description->name.containsIgnoreCase("cifrotronika")
                || description->fileOrIdentifier.containsIgnoreCase("cifrotronika"))
            {
                selected = description;
                break;
            }
        }
        require(selected != nullptr,
                "VST3 description selection",
                "no scanned description name/file contains cifrotronika");

        juce::String loadError;
        instance = formats.createPluginInstance(*selected, kSampleRate, kBlockSize, loadError);
        require(instance != nullptr,
                "synchronous VST3 instantiation",
                loadError.toStdString());
        require(instance->getName() == "cifrotronika",
                "plugin name",
                "expected cifrotronika, found " + instance->getName().toStdString());
        require(instance->hasEditor(), "plugin editor availability", "hasEditor() returned false");

        const auto parameters = validateParameters(*instance);
        std::cout << "Loaded " << instance->getName() << " with 17 required automatable parameters ("
                  << instance->getParameters().size() << " hosted entries).\n";

        instance->prepareToPlay(kSampleRate, kBlockSize);
        const auto latency = instance->getLatencySamples();
        require(latency >= 0, "plugin latency", "getLatencySamples() returned a negative value");
        std::cout << "Audio: 48000 Hz, 512-sample blocks, 1 kHz stereo sine at -12 dBFS; latency="
                  << latency << " samples, warm-up=" << (latency + 4096) << " samples.\n";

        double phase = 0.0;
        normalMetrics = measureAudio(*instance, phase, latency + 4096, 96000, "normal audio");

        setBool(parameters, "bypass", true);
        processBlocks(*instance, phase, 1, "bypass activation");
        require(getParameter(parameters, "bypass", "bypass state")->getValue() >= 0.5f,
                "bypass activation", "actual bypass parameter is not enabled");
        const auto bypassLatency = instance->getLatencySamples();
        require(bypassLatency >= 0, "bypass latency", "negative latency after enabling bypass");
        const auto bypassMetrics = measureAudio(*instance, phase, bypassLatency + 4096, 48000, "bypass audio");
        require(bypassMetrics.peak > 0.001 && bypassMetrics.rms > 0.001,
                "bypass delayed output",
                "no nonzero output after warm-up");

        setBool(parameters, "bypass", false);
        processBlocks(*instance, phase, 1, "bypass restore");
        require(getParameter(parameters, "bypass", "bypass restore")->getValue() < 0.5f,
                "bypass restore", "actual bypass parameter is still enabled");

        setFloatDb(parameters, "inputGain", 3.0);
        setFloatDb(parameters, "outputGain", -2.0);
        processBlocks(*instance, phase, 2, "gain-match baseline");
        setBool(parameters, "gainMatch", true);
        processBlocks(*instance, phase, 1, "gain-match enable");
        setFloatDb(parameters, "inputGain", 6.0);
        processBlocks(*instance, phase, 4, "gain-match compensation");
        pumpMessages();

        const auto matchedOutput = getFloatDb(parameters, "outputGain");
        require(std::abs(matchedOutput + 5.0) <= 0.02,
                "gainMatch compensation",
                "expected outputGain -5 dB within 0.02, found " + std::to_string(matchedOutput));
        std::cout << "gainMatch: inputGain=+6 dB, outputGain=" << matchedOutput << " dB.\n";

        setBool(parameters, "gainMatch", false);
        processBlocks(*instance, phase, 1, "gain-match disable");
        require(getParameter(parameters, "gainMatch", "gain-match disable")->getValue() < 0.5f,
                "gain-match disable", "actual gainMatch parameter is still enabled");

        juce::MemoryBlock savedState;
        instance->getStateInformation(savedState);
        require(savedState.getSize() > 0, "state getStateInformation", "saved state is empty");
        const auto savedInput = getFloatDb(parameters, "inputGain");
        const auto mutatedInput = savedInput >= 0.0 ? -7.5 : 7.5;
        setFloatDb(parameters, "inputGain", mutatedInput);
        require(std::abs(getFloatDb(parameters, "inputGain") - savedInput) > 0.1,
                "state mutation", "inputGain did not change before restore");
        instance->setStateInformation(savedState.getData(), static_cast<int>(savedState.getSize()));
        pumpMessages();
        const auto restoredInput = getFloatDb(parameters, "inputGain");
        require(std::abs(restoredInput - savedInput) <= 0.005,
                "state roundtrip",
                "expected inputGain " + std::to_string(savedInput)
                    + ", found " + std::to_string(restoredInput));
        std::cout << "State roundtrip: inputGain restored to " << restoredInput << " dB.\n";

        validateHostEditor(*instance);

        instance->releaseResources();
        instance.reset();

        std::cout << "SUCCESS: cifrotronika (DakMega), required_parameters=17, audio RMS="
                  << normalMetrics.rms << ", peak=" << normalMetrics.peak << '\n';
        return 0;
    }
    catch (...)
    {
        if (instance != nullptr)
            instance->releaseResources();
        throw;
    }
}
} // namespace

int main(int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI initialiser;
    juce::AudioPluginFormatManager formats;

    try
    {
        formats.addFormat(std::make_unique<juce::VST3PluginFormat>());
        const juce::File bundle(argc > 1
                                    ? juce::File(argv[1])
                                    : juce::File::getCurrentWorkingDirectory().getChildFile("cifrotronika_artefacts/Release/VST3/cifrotronika.vst3"));
        const juce::File outputDirectory(argc > 2
                                             ? juce::File(argv[2])
                                             : juce::File::getCurrentWorkingDirectory().getChildFile("validation"));
        std::cout << "VST3 bundle: " << bundle.getFullPathName() << '\n'
                  << "Output directory: " << outputDirectory.getFullPathName() << '\n';
        return runValidation(formats, bundle, outputDirectory);
    }
    catch (const std::exception& exception)
    {
        std::cerr << "FAILED: " << exception.what() << '\n';
        return 1;
    }
    catch (...)
    {
        std::cerr << "FAILED: unknown validation exception\n";
        return 1;
    }
}
