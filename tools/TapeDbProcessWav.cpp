#include <tapedb/TapeEngine.hpp>
#include <tapedb/TapeDbPackage.hpp>
#include <tapedb/PhaseResponseFir.hpp>
#include <juce_core/juce_core.h>
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <iostream>
#include <memory>
#include <string>

int main(int argc, char* argv[])
{
    if (argc < 4)
    {
        std::cerr << "Usage: tapedb_process_wav <input_wav> <preset_dir> <output_wav> [in_gain_db] [out_gain_db] [flags...]\n";
        return 1;
    }

    juce::File inputFile = juce::File::createFileWithoutCheckingPath(juce::String::fromUTF8(argv[1]));
    juce::File presetDir  = juce::File::createFileWithoutCheckingPath(juce::String::fromUTF8(argv[2]));
    juce::File outputFile = juce::File::createFileWithoutCheckingPath(juce::String::fromUTF8(argv[3]));

    auto isNumber = [](const std::string& s) {
        if (s.empty()) return false;
        size_t start = (s[0] == '-' || s[0] == '+') ? 1 : 0;
        if (start == s.size()) return false;
        bool hasDigits = false;
        bool hasDot = false;
        for (size_t i = start; i < s.size(); ++i) {
            if (std::isdigit(static_cast<unsigned char>(s[i]))) hasDigits = true;
            else if (s[i] == '.' && !hasDot) hasDot = true;
            else return false;
        }
        return hasDigits;
    };

    float inGainDb = 0.0f;
    float outGainDb = 0.0f;
    if (argc > 4 && isNumber(argv[4]))
        inGainDb = std::stof(argv[4]);
    if (argc > 5 && isNumber(argv[5]))
        outGainDb = std::stof(argv[5]);

    bool bypassWf = false;
    bool bypassNoise = false;
    bool bypassHiss = false;
    bool bypassElectronics = false;
    bool bypassLinear = false;
    bool bypassBump = false;
    bool bypassWallace = false;
    bool bypassSat = false;
    bool bypassHyst = false;
    bool bypassSlew = false;
    bool bypassAzimuth = false;
    bool masterMode = false;
    bool preciseSimulation = true;
    bool directPhase = false;

    bool unknownFlag = false;
    for (int i = 4; i < argc; ++i)
    {
        std::string arg = argv[i];
        if (isNumber(arg)) continue;
        if (arg == "--no-wf") bypassWf = true;
        else if (arg == "--no-noise") bypassNoise = true;
        else if (arg == "--no-hiss") bypassHiss = true;
        else if (arg == "--no-electronics") bypassElectronics = true;
        else if (arg == "--no-linear") bypassLinear = true;
        else if (arg == "--no-bump") bypassBump = true;
        else if (arg == "--no-wallace") bypassWallace = true;
        else if (arg == "--no-sat") bypassSat = true;
        else if (arg == "--no-hyst") bypassHyst = true;
        else if (arg == "--no-slew") bypassSlew = true;
        else if (arg == "--no-azimuth") bypassAzimuth = true;
        else if (arg == "--master") masterMode = true;
        else if (arg == "--precise") preciseSimulation = true;
        else if (arg == "--no-precise") preciseSimulation = false;
        else if (arg == "--direct-phase") directPhase = true;
        else
        {
            std::cerr << "Unknown flag: " << arg << "\n";
            unknownFlag = true;
        }
    }
    if (unknownFlag)
        return 1;

    if (!inputFile.existsAsFile())
    {
        std::cerr << "Input file does not exist: " << inputFile.getFullPathName() << "\n";
        return 1;
    }

    if (!presetDir.isDirectory())
    {
        std::cerr << "Preset directory does not exist: " << presetDir.getFullPathName() << "\n";
        return 1;
    }

    juce::AudioFormatManager formatManager;
    formatManager.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(inputFile));
    if (!reader)
    {
        std::cerr << "Failed to open input audio file: " << inputFile.getFullPathName() << "\n";
        return 1;
    }

    const double sampleRate = reader->sampleRate;
    const int numChannels = static_cast<int>(reader->numChannels);
    const juce::int64 numSamples = reader->lengthInSamples;

    // Load package
    auto pkg = tapedb::TapeDbPackage::loadFromDirectory(presetDir);
    if (!pkg)
    {
        std::cerr << "Failed to load TapeDb package from: " << presetDir.getFullPathName() << "\n";
        return 1;
    }

    tapedb::ProcessConfig config;
    config.sampleRate = sampleRate;
    config.maxBlockSize = 512;
    config.numChannels = 2;

    tapedb::TapeEngine engine;
    engine.prepare(config);
    engine.loadPreset(*pkg);
    std::unique_ptr<tapedb::PhaseResponseFir> directFir;
    if (directPhase)
    {
        directFir = std::make_unique<tapedb::PhaseResponseFir>();
        directFir->prepare(config.sampleRate, config.maxBlockSize, config.numChannels);
        directFir->loadFromPackage(*pkg);
    }

    if (bypassWf)
        engine.getWowFlutterEngine().setBypass(true);
    if (bypassNoise || bypassHiss)
        engine.getNoiseGenerator().setHissEnabled(false);
    if (bypassNoise || bypassElectronics)
        engine.getNoiseGenerator().setElectronicsEnabled(false);
    if (bypassLinear)
    {
        engine.getLinearMasterFir().loadTaps(0, nullptr, 0);
        engine.getLinearMasterFir().loadTaps(1, nullptr, 0);
    }
    if (bypassBump)
        engine.getHeadBumpFilter().setParameters(50.0f, 0.0f, 1.0f, sampleRate, false);
    if (bypassWallace)
        engine.getWallaceFilter().loadTaps({1.0f}, sampleRate);
    if (bypassSat)
        engine.getSaturation3dEngine().setBypass(true);
    if (bypassHyst)
        engine.getHysteresisEngine().setBypass(true);
    if (bypassAzimuth)
        engine.getAzimuthFilter().setAzimuthDelayUs(0.0f);

    engine.setPreciseSimulation(preciseSimulation);
    engine.configureLatency(true, !bypassWf, !bypassAzimuth, false);
    std::cout << "Precise active: " << (engine.isPreciseActive() ? "yes" : "no")
              << ", latency samples: " << engine.getLatencySamples()
              << ", tail samples: " << engine.getTailLengthSamples() << "\n";
    if (engine.isPreciseActive())
    {
        for (float level : {-24.0f, -12.0f, -9.645f, -6.0f, 0.0f})
        {
            const auto response = engine.getPreciseTransferFunction(1000.0, level, 0);
            std::cout << "Precise H(1kHz, " << level << " VU): magnitude="
                      << std::abs(response) << ", phase=" << std::arg(response) << "\n";
        }
    }

    tapedb::AudioParams params;
    params.inputGainDb = inGainDb;
    params.outputGainDb = outGainDb;
    params.bypass = false;
    params.masterMode = masterMode;
    params.slewRateLimiter = !bypassSlew;
    params.wowFlutterEnabled = !bypassWf;
    params.noiseEnabled = !(bypassNoise || bypassHiss || bypassElectronics);
    params.azimuthEnabled = !bypassAzimuth;
    if (masterMode)
        engine.setFlattestChannelLinear(true);

    // Read input into AudioBuffer
    juce::AudioBuffer<float> buffer(2, static_cast<int>(numSamples));
    if (numChannels == 1)
    {
        reader->read(&buffer, 0, static_cast<int>(numSamples), 0, true, false);
        buffer.copyFrom(1, 0, buffer, 0, 0, static_cast<int>(numSamples));
    }
    else
    {
        reader->read(&buffer, 0, static_cast<int>(numSamples), 0, true, true);
    }

    // Process in blocks of 512
    constexpr int blockSize = 512;
    for (int offset = 0; offset < static_cast<int>(numSamples); offset += blockSize)
    {
        const int samplesToProcess = std::min(blockSize, static_cast<int>(numSamples) - offset);
        float* channels[2] = {
            buffer.getWritePointer(0, offset),
            buffer.getWritePointer(1, offset)
        };
        if (directFir)
            directFir->process(channels, 2, samplesToProcess);
        else
            engine.process(channels, 2, samplesToProcess, params);
    }

    // Write to output file (24-bit PCM WAV)
    outputFile.deleteFile();
    std::unique_ptr<juce::FileOutputStream> outStream(outputFile.createOutputStream());
    if (!outStream)
    {
        std::cerr << "Failed to create output stream for: " << outputFile.getFullPathName() << "\n";
        return 1;
    }

    juce::WavAudioFormat wavFormat;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    std::unique_ptr<juce::AudioFormatWriter> writer(wavFormat.createWriterFor(
        outStream.get(),
        sampleRate,
        2,
        24,
        {},
        0
    ));
#pragma clang diagnostic pop

    if (!writer)
    {
        std::cerr << "Failed to create WAV writer for: " << outputFile.getFullPathName() << "\n";
        return 1;
    }
    outStream.release(); // Writer took ownership

    writer->writeFromAudioSampleBuffer(buffer, 0, static_cast<int>(numSamples));
    writer.reset();

    std::cout << "Successfully rendered: " << outputFile.getFullPathName() << "\n";
    return 0;
}
