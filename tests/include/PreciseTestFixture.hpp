#pragma once

#include <juce_core/juce_core.h>

#include <bit>
#include <cmath>
#include <concepts>
#include <complex>
#include <cstdint>
#include <functional>
#include <numbers>
#include <utility>
#include <vector>

namespace tapedb::test
{

struct TemporaryPackage
{
    juce::File directory;

    TemporaryPackage()
        : directory(juce::File::getSpecialLocation(juce::File::tempDirectory)
                        .getChildFile("tapedb_phase_test_" + juce::Uuid().toString()))
    {
        directory.createDirectory();
    }

    ~TemporaryPackage()
    {
        directory.deleteRecursively();
    }

    TemporaryPackage(const TemporaryPackage&) = delete;
    TemporaryPackage& operator=(const TemporaryPackage&) = delete;
    TemporaryPackage(TemporaryPackage&& other) noexcept
        : directory(std::move(other.directory))
    {
        other.directory = juce::File();
    }
    TemporaryPackage& operator=(TemporaryPackage&& other) noexcept
    {
        if (this != &other)
        {
            directory.deleteRecursively();
            directory = std::move(other.directory);
            other.directory = juce::File();
        }
        return *this;
    }
};

struct PrecisePackageOptions
{
    int fftSize{64};
    int sampleRate{48000};
    std::vector<float> levels{-12.0f, 0.0f, 12.0f};
    std::vector<float> bulkLeft;
    std::vector<float> bulkRight;
    int alignedLeft{0};
    int alignedRight{0};
    bool includePhase{true};
    std::function<std::complex<float>(int channel, int level, int bin)> response;
    std::function<float(int channel, int level, int bin)> confidence;
    std::function<float(int channel, float levelVu, float frequencyHz)> magnitudeDb;
};

inline juce::var floatArray(const std::vector<float>& values)
{
    juce::Array<juce::var> array;
    for (float value : values)
        array.add(value);
    return array;
}

inline void writeJson(const juce::File& file, const juce::var& value)
{
    file.replaceWithText(juce::JSON::toString(value));
}

inline void writePhaseRecords(const juce::File& file, const std::vector<float>& records)
{
    std::vector<std::uint8_t> bytes(records.size() * sizeof(float));
    for (size_t i = 0; i < records.size(); ++i)
    {
        const std::uint32_t bits = std::bit_cast<std::uint32_t>(records[i]);
        for (int byte = 0; byte < 4; ++byte)
            bytes[i * sizeof(float) + static_cast<size_t>(byte)] = static_cast<std::uint8_t>(bits >> (8U * byte));
    }
    file.replaceWithData(bytes.data(), static_cast<int>(bytes.size()));
}

inline void overwriteFloatLe(const juce::File& file, size_t floatIndex, float value)
{
    juce::MemoryBlock bytes;
    file.loadFileAsData(bytes);
    const std::uint32_t bits = std::bit_cast<std::uint32_t>(value);
    for (int byte = 0; byte < 4; ++byte)
        bytes[static_cast<int>(floatIndex * sizeof(float) + static_cast<size_t>(byte))] =
            static_cast<std::uint8_t>(bits >> (8U * byte));
    file.replaceWithData(bytes.getData(), static_cast<int>(bytes.getSize()));
}

inline TemporaryPackage makePrecisePackage(const PrecisePackageOptions& options = {})
{
    TemporaryPackage package;
    auto manifestObject = std::make_unique<juce::DynamicObject>();
    manifestObject->setProperty("tape_database_version", "2.1.0");
    auto device = std::make_unique<juce::DynamicObject>();
    device->setProperty("machine_name", "Phase Test");
    device->setProperty("tape_formulation", "Synthetic");
    device->setProperty("operating_sample_rate_hz", options.sampleRate);
    manifestObject->setProperty("device_profile", juce::var(device.release()));
    auto calibration = std::make_unique<juce::DynamicObject>();
    calibration->setProperty("nominal_0vu_rms_dbfs", -13.3f);
    manifestObject->setProperty("calibration_levels", juce::var(calibration.release()));
    auto modules = std::make_unique<juce::DynamicObject>();
    modules->setProperty("linear_ir", false);
    modules->setProperty("hysteresis", false);
    modules->setProperty("noise_profile", false);
    modules->setProperty("wow_flutter", false);
    modules->setProperty("tape_3d_fan", true);
    manifestObject->setProperty("modules_included", juce::var(modules.release()));
    writeJson(package.directory.getChildFile("manifest.json"), juce::var(manifestObject.release()));

    auto curvesObject = std::make_unique<juce::DynamicObject>();
    curvesObject->setProperty("name", "Synthetic phase fixture");
    curvesObject->setProperty("sample_rate", options.sampleRate);
    curvesObject->setProperty("levels_vu", floatArray(options.levels));
    curvesObject->setProperty("frequencies", floatArray({0.0f, static_cast<float>(options.sampleRate) * 0.25f,
                                                          static_cast<float>(options.sampleRate) * 0.5f}));
    juce::Array<juce::var> steps;
    for (size_t level = 0; level < options.levels.size(); ++level)
    {
        auto step = std::make_unique<juce::DynamicObject>();
        step->setProperty("step_index", static_cast<int>(level));
        step->setProperty("level_vu", options.levels[level]);
        for (int channel = 0; channel < 2; ++channel)
        {
            std::vector<float> magnitude;
            for (float frequency : {0.0f, static_cast<float>(options.sampleRate) * 0.25f,
                                    static_cast<float>(options.sampleRate) * 0.5f})
                magnitude.push_back(options.magnitudeDb
                    ? options.magnitudeDb(channel, options.levels[level], frequency) : 0.0f);
            step->setProperty(channel == 0 ? "mag_l_norm" : "mag_r_norm", floatArray(magnitude));
            step->setProperty(channel == 0 ? "mag_s_norm" : "mag_s_norm", floatArray(magnitude));
        }
        steps.add(juce::var(step.release()));
    }
    curvesObject->setProperty("steps", steps);
    writeJson(package.directory.getChildFile("curves_3d_fan.json"), juce::var(curvesObject.release()));

    if (options.includePhase)
    {
        const int bins = options.fftSize / 2 + 1;
        auto phaseObject = std::make_unique<juce::DynamicObject>();
        phaseObject->setProperty("schema_version", "1.0");
        phaseObject->setProperty("sample_rate_hz", options.sampleRate);
        phaseObject->setProperty("fft_size", options.fftSize);
        phaseObject->setProperty("frequency_bins", bins);
        phaseObject->setProperty("levels_vu", floatArray(options.levels));
        auto channels = std::make_unique<juce::Array<juce::var>>();
        channels->add("l");
        channels->add("r");
        phaseObject->setProperty("channels", juce::var(*channels.release()));
        phaseObject->setProperty("layout", "level_major_frequency_major_f32");
        auto fields = std::make_unique<juce::Array<juce::var>>();
        for (const char* field : {"real", "imag", "confidence", "group_delay_ms", "excess_phase_deg"})
            fields->add(field);
        phaseObject->setProperty("record_fields", juce::var(*fields.release()));
        phaseObject->setProperty("time_reference", "common_peak_aligned");
        phaseObject->setProperty("magnitude_source", "complementary_stitched");
        phaseObject->setProperty("phase_source", "measured_ir_fft");
        auto calibrationObject = std::make_unique<juce::DynamicObject>();
        phaseObject->setProperty("apparatus_calibration", juce::var(calibrationObject.release()));

        auto files = std::make_unique<juce::DynamicObject>();
        auto bulk = std::make_unique<juce::DynamicObject>();
        auto aligned = std::make_unique<juce::DynamicObject>();
        std::vector<float> leftBulk = options.bulkLeft.empty()
            ? std::vector<float>(options.levels.size(), 0.0f) : options.bulkLeft;
        std::vector<float> rightBulk = options.bulkRight.empty()
            ? std::vector<float>(options.levels.size(), 0.0f) : options.bulkRight;
        bulk->setProperty("l", floatArray(leftBulk));
        bulk->setProperty("r", floatArray(rightBulk));
        aligned->setProperty("l", options.alignedLeft);
        aligned->setProperty("r", options.alignedRight);
        phaseObject->setProperty("bulk_delay_samples", juce::var(bulk.release()));
        phaseObject->setProperty("aligned_latency_samples", juce::var(aligned.release()));

        for (int channel = 0; channel < 2; ++channel)
        {
            const juce::String filename = channel == 0 ? "phase_response_l.bin" : "phase_response_r.bin";
            files->setProperty(channel == 0 ? "l" : "r", filename);
            std::vector<float> records;
            records.reserve(options.levels.size() * static_cast<size_t>(bins) * 5U);
            for (size_t level = 0; level < options.levels.size(); ++level)
            {
                for (int bin = 0; bin < bins; ++bin)
                {
                    const auto response = options.response
                        ? options.response(channel, static_cast<int>(level), bin)
                        : std::complex<float>(1.0f, 0.0f);
                    const float confidence = options.confidence
                        ? options.confidence(channel, static_cast<int>(level), bin) : 1.0f;
                    records.push_back(response.real());
                    records.push_back(response.imag());
                    records.push_back(confidence);
                    records.push_back(0.0f);
                    records.push_back(0.0f);
                }
            }
            writePhaseRecords(package.directory.getChildFile(filename), records);
        }
        phaseObject->setProperty("files", juce::var(files.release()));
        writeJson(package.directory.getChildFile("phase_response.json"), juce::var(phaseObject.release()));
    }
    return package;
}

template <typename Transform>
    requires std::invocable<Transform&, PrecisePackageOptions&>
inline TemporaryPackage makePrecisePackage(Transform&& transform)
{
    PrecisePackageOptions options;
    transform(options);
    return makePrecisePackage(options);
}

inline std::complex<float> pureDelayResponse(int channel, int level, int bin, int fftSize, int sampleRate,
                                              float delaySamples)
{
    (void)channel;
    (void)level;
    (void)sampleRate;
    const float omega = 2.0f * static_cast<float>(std::numbers::pi) * static_cast<float>(bin) /
                        static_cast<float>(fftSize);
    return std::polar(1.0f, -omega * delaySamples);
}

} // namespace tapedb::test
