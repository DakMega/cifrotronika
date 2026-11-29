#include "tapedb/TapeDbPackage.hpp"
#include "tapedb/LicenseManager.hpp"

extern "C" {
#include "monocypher.h"
}

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <unordered_map>

namespace tapedb
{

namespace
{

#pragma pack(push, 1)
struct SaturationHeader
{
    char magic[4];      // "T3DF" (0x54, 0x33, 0x44, 0x46)
    uint32_t nLevels;   // 64
    uint32_t nFreqs;    // 128
    float levelMin;     // -24.0f
    float levelMax;     // 12.0f
};
#pragma pack(pop)

struct PackageSource
{
    virtual ~PackageSource() = default;
    virtual std::string describe(const juce::String& relPath) const = 0;
    virtual bool exists(const juce::String& relPath) const = 0;
    virtual int64_t getSize(const juce::String& relPath) const = 0;
    virtual juce::MemoryBlock readBytes(const juce::String& relPath) const = 0;

    juce::var parseJson(const juce::String& relPath) const
    {
        const auto mb = readBytes(relPath);
        return juce::JSON::parse(juce::String::fromUTF8(static_cast<const char*>(mb.getData()),
                                                        static_cast<int>(mb.getSize())));
    }
};

struct DirectorySource final : PackageSource
{
    explicit DirectorySource(const juce::File& dir) : root(dir) {}

    std::string describe(const juce::String& relPath) const override
    {
        return root.getChildFile(relPath).getFullPathName().toStdString();
    }

    bool exists(const juce::String& relPath) const override
    {
        return root.getChildFile(relPath).existsAsFile();
    }

    int64_t getSize(const juce::String& relPath) const override
    {
        return root.getChildFile(relPath).getSize();
    }

    juce::MemoryBlock readBytes(const juce::String& relPath) const override
    {
        const juce::File f = root.getChildFile(relPath);
        juce::MemoryBlock mb;
        if (!f.loadFileAsData(mb))
            throw std::runtime_error("TapeDbPackage: failed to read file: " + f.getFullPathName().toStdString());
        return mb;
    }

    juce::File root;
};

struct ZipMemorySource final : PackageSource
{
    explicit ZipMemorySource(const juce::MemoryBlock& zipData, const juce::File& srcFile)
        : memStream(zipData, false), zip(memStream), sourceFile(srcFile)
    {
        for (int i = 0; i < zip.getNumEntries(); ++i)
        {
            if (const auto* entry = zip.getEntry(i))
            {
                juce::String name = entry->filename.replaceCharacter('\\', '/');
                while (name.startsWithChar('/'))
                    name = name.substring(1);
                entryIndex[name.toStdString()] = i;
            }
        }
    }

    std::string describe(const juce::String& relPath) const override
    {
        return (sourceFile.getFullPathName() + "!" + relPath).toStdString();
    }

    bool exists(const juce::String& relPath) const override
    {
        return entryIndex.find(relPath.toStdString()) != entryIndex.end();
    }

    int64_t getSize(const juce::String& relPath) const override
    {
        auto it = entryIndex.find(relPath.toStdString());
        if (it == entryIndex.end())
            return 0;
        const auto* entry = zip.getEntry(it->second);
        return entry != nullptr ? entry->uncompressedSize : 0;
    }

    juce::MemoryBlock readBytes(const juce::String& relPath) const override
    {
        auto it = entryIndex.find(relPath.toStdString());
        if (it == entryIndex.end())
            throw std::runtime_error("TapeDbPackage: entry not found in .tpdb: " + relPath.toStdString());
        std::unique_ptr<juce::InputStream> entryStream(zip.createStreamForEntry(it->second));
        if (!entryStream)
            throw std::runtime_error("TapeDbPackage: failed to decompress entry in .tpdb: " + relPath.toStdString());
        juce::MemoryBlock mb;
        entryStream->readIntoMemoryBlock(mb);
        return mb;
    }

    juce::MemoryInputStream memStream;
    mutable juce::ZipFile zip;
    juce::File sourceFile;
    std::unordered_map<std::string, int> entryIndex;
};

void ensureFiniteValues(const std::vector<float>& values, const std::string& contextName)
{
    if (!std::all_of(values.begin(), values.end(), [](float value) { return std::isfinite(value); }))
        throw std::runtime_error("TapeDbPackage: non-finite value in " + contextName);
}

std::vector<float> loadRawFloatVector(const PackageSource& src, const juce::String& relPath, size_t expectedCount, const std::string& contextName)
{
    if (!src.exists(relPath))
    {
        throw std::runtime_error("TapeDbPackage: required binary file not found: " +
                                 src.describe(relPath) + " (" + contextName + ")");
    }

    const int64_t expectedBytes = static_cast<int64_t>(expectedCount * sizeof(float));
    const int64_t actualBytes = src.getSize(relPath);

    if (actualBytes != expectedBytes)
    {
        throw std::runtime_error("TapeDbPackage: file size mismatch for " + relPath.toStdString() +
                                 ": expected " + std::to_string(expectedBytes) + " bytes, got " +
                                 std::to_string(actualBytes) + " bytes (" + contextName + ")");
    }

    const juce::MemoryBlock mb = src.readBytes(relPath);
    if (static_cast<int64_t>(mb.getSize()) != expectedBytes)
        throw std::runtime_error("TapeDbPackage: read size mismatch for " + src.describe(relPath));

    std::vector<float> data(expectedCount);
    std::memcpy(data.data(), mb.getData(), static_cast<size_t>(expectedBytes));
    ensureFiniteValues(data, contextName);
    return data;
}

std::vector<float> loadVariableFloatVector(const PackageSource& src, const juce::String& relPath)
{
    if (!src.exists(relPath))
        return {};
    constexpr int64_t kMaxVariableFloatBytes = 256LL * 1024LL * 1024LL;
    const int64_t bytes = src.getSize(relPath);
    if (bytes <= 0 || bytes > kMaxVariableFloatBytes || (bytes % static_cast<int64_t>(sizeof(float))) != 0)
        throw std::runtime_error("TapeDbPackage: invalid float vector size for " + src.describe(relPath));
    const juce::MemoryBlock mb = src.readBytes(relPath);
    std::vector<float> data(static_cast<size_t>(bytes / static_cast<int64_t>(sizeof(float))));
    std::memcpy(data.data(), mb.getData(), static_cast<size_t>(bytes));
    ensureFiniteValues(data, relPath.toStdString());
    return data;
}

std::vector<float> loadOptionalRawFloatVector(const PackageSource& src, const juce::String& relPath, size_t expectedCount, const std::string& contextName)
{
    if (!src.exists(relPath))
        return {};
    return loadRawFloatVector(src, relPath, expectedCount, contextName);
}

int requirePhaseInteger(const juce::var& object, const char* key, int minimum, int maximum)
{
    const auto value = object.getProperty(key, juce::var());
    if (!value.isInt())
        throw std::runtime_error(std::string("TapeDbPackage: phase_response.") + key + " must be an integer");
    const int integer = static_cast<int>(value);
    if (integer < minimum || integer > maximum)
        throw std::runtime_error(std::string("TapeDbPackage: phase_response.") + key + " is out of range");
    return integer;
}

std::vector<std::string> requirePhaseStringArray(const juce::var& object, const char* key,
                                                  const std::vector<std::string>& expected)
{
    const auto* array = object.getProperty(key, juce::var()).getArray();
    if (array == nullptr || static_cast<size_t>(array->size()) != expected.size())
        throw std::runtime_error(std::string("TapeDbPackage: invalid phase_response.") + key);
    std::vector<std::string> values;
    values.reserve(expected.size());
    for (size_t i = 0; i < expected.size(); ++i)
    {
        if (!(*array)[static_cast<int>(i)].isString())
            throw std::runtime_error(std::string("TapeDbPackage: non-string value in phase_response.") + key);
        values.push_back((*array)[static_cast<int>(i)].toString().toStdString());
        if (values.back() != expected[i])
            throw std::runtime_error(std::string("TapeDbPackage: unexpected value in phase_response.") + key);
    }
    return values;
}

bool isPhaseNumber(const juce::var& value)
{
    return value.isInt() || value.isDouble();
}

std::vector<float> requirePhaseFloatArray(const juce::var& object, const char* key, size_t expectedCount)
{
    const auto* array = object.getProperty(key, juce::var()).getArray();
    if (array == nullptr || static_cast<size_t>(array->size()) != expectedCount)
        throw std::runtime_error(std::string("TapeDbPackage: invalid phase_response.") + key + " length");
    std::vector<float> values(expectedCount);
    for (size_t i = 0; i < expectedCount; ++i)
    {
        if (!isPhaseNumber((*array)[static_cast<int>(i)]))
            throw std::runtime_error(std::string("TapeDbPackage: non-numeric value in phase_response.") + key);
        values[i] = static_cast<float>((*array)[static_cast<int>(i)]);
        if (!std::isfinite(values[i]))
            throw std::runtime_error(std::string("TapeDbPackage: non-finite value in phase_response.") + key);
    }
    return values;
}

std::string requirePhaseSidecarFilename(const juce::var& files, const char* channel)
{
    const auto value = files.getProperty(channel, juce::var());
    if (!value.isString())
        throw std::runtime_error(std::string("TapeDbPackage: phase_response.files.") + channel + " must be a string");
    const std::string filename = value.toString().toStdString();
    if (filename.empty() || filename == "." || filename == ".." ||
        filename.find('/') != std::string::npos || filename.find('\\') != std::string::npos)
        throw std::runtime_error(std::string("TapeDbPackage: unsafe phase sidecar filename for channel ") + channel);
    return filename;
}

std::vector<PhaseResponseRecord> loadPhaseSidecar(const PackageSource& src, const juce::String& relPath, size_t expectedRecords)
{
    constexpr int64_t kMaxSidecarBytes = 512LL * 1024LL * 1024LL;
    const size_t expectedBytes = expectedRecords * 5U * sizeof(float);
    const int64_t actualBytes = src.getSize(relPath);
    if (!src.exists(relPath))
        throw std::runtime_error("TapeDbPackage: phase sidecar not found: " + src.describe(relPath));
    if (actualBytes < 0 || actualBytes > kMaxSidecarBytes || static_cast<uint64_t>(actualBytes) != expectedBytes)
        throw std::runtime_error("TapeDbPackage: phase sidecar size mismatch for " + relPath.toStdString() +
                                 ": expected " + std::to_string(expectedBytes) + " bytes, got " +
                                 std::to_string(actualBytes));

    const juce::MemoryBlock mb = src.readBytes(relPath);
    if (mb.getSize() != expectedBytes)
        throw std::runtime_error("TapeDbPackage: failed to read phase sidecar: " + src.describe(relPath));
    const auto* bytes = static_cast<const unsigned char*>(mb.getData());

    std::vector<PhaseResponseRecord> records(expectedRecords);
    for (size_t record = 0; record < expectedRecords; ++record)
    {
        auto readFloatLe = [&](size_t field) {
            const size_t offset = (record * 5U + field) * sizeof(float);
            const uint32_t bits = static_cast<uint32_t>(bytes[offset]) |
                                  (static_cast<uint32_t>(bytes[offset + 1]) << 8U) |
                                  (static_cast<uint32_t>(bytes[offset + 2]) << 16U) |
                                  (static_cast<uint32_t>(bytes[offset + 3]) << 24U);
            float value = 0.0f;
            std::memcpy(&value, &bits, sizeof(value));
            return value;
        };

        auto& target = records[record];
        target.real = readFloatLe(0);
        target.imag = readFloatLe(1);
        target.confidence = readFloatLe(2);
        target.groupDelayMs = readFloatLe(3);
        target.excessPhaseDeg = readFloatLe(4);
        if (!std::isfinite(target.real) || !std::isfinite(target.imag) ||
            !std::isfinite(target.confidence) || !std::isfinite(target.groupDelayMs) ||
            !std::isfinite(target.excessPhaseDeg))
            throw std::runtime_error("TapeDbPackage: non-finite value in phase sidecar " + relPath.toStdString());
        if (target.confidence < 0.0f || target.confidence > 1.0f)
            throw std::runtime_error("TapeDbPackage: phase confidence outside [0, 1] in " + relPath.toStdString());
    }
    return records;
}

void loadOptionalPhaseResponse(const PackageSource& src, PhaseResponseSpec& phase)
{
    if (!src.exists("phase_response.json"))
        return;

    const auto parsed = src.parseJson("phase_response.json");
    if (!parsed.isObject())
        throw std::runtime_error("TapeDbPackage: failed to parse phase_response.json as an object");
    if (parsed.getProperty("schema_version", juce::var()).toString() != "1.0")
        throw std::runtime_error("TapeDbPackage: unsupported phase_response schema_version (expected '1.0')");

    phase.sampleRateHz = requirePhaseInteger(parsed, "sample_rate_hz", 8000, 768000);
    phase.fftSize = requirePhaseInteger(parsed, "fft_size", 16, 65536);
    phase.frequencyBins = requirePhaseInteger(parsed, "frequency_bins", 9, 32769);
    if ((phase.fftSize & (phase.fftSize - 1)) != 0)
        throw std::runtime_error("TapeDbPackage: phase_response.fft_size must be a power of two");
    if (phase.frequencyBins != phase.fftSize / 2 + 1)
        throw std::runtime_error("TapeDbPackage: phase_response.frequency_bins does not match fft_size");

    const auto* levels = parsed.getProperty("levels_vu", juce::var()).getArray();
    if (levels == nullptr || levels->size() == 0 || levels->size() > 256)
        throw std::runtime_error("TapeDbPackage: invalid phase_response.levels_vu");
    phase.levelsVu.reserve(static_cast<size_t>(levels->size()));
    for (const auto& value : *levels)
    {
        if (!isPhaseNumber(value))
            throw std::runtime_error("TapeDbPackage: non-numeric phase level");
        const float level = static_cast<float>(value);
        if (!std::isfinite(level) || (!phase.levelsVu.empty() && level <= phase.levelsVu.back()))
            throw std::runtime_error("TapeDbPackage: phase levels must be finite and strictly increasing");
        phase.levelsVu.push_back(level);
    }

    phase.channels = requirePhaseStringArray(parsed, "channels", {"l", "r"});
    const auto layoutValue = parsed.getProperty("layout", juce::var());
    if (!layoutValue.isString() || layoutValue.toString() != "level_major_frequency_major_f32")
        throw std::runtime_error("TapeDbPackage: unsupported phase_response.layout");
    phase.layout = layoutValue.toString().toStdString();
    phase.recordFields = requirePhaseStringArray(parsed, "record_fields",
                                                  {"real", "imag", "confidence", "group_delay_ms", "excess_phase_deg"});
    phase.timeReference = parsed.getProperty("time_reference", juce::var()).toString().toStdString();
    if (phase.timeReference != "common_peak_aligned")
        throw std::runtime_error("TapeDbPackage: unsupported phase_response.time_reference");
    phase.magnitudeSource = parsed.getProperty("magnitude_source", juce::var()).toString().toStdString();
    if (phase.magnitudeSource != "complementary_stitched")
        throw std::runtime_error("TapeDbPackage: unsupported phase_response.magnitude_source");
    phase.phaseSource = parsed.getProperty("phase_source", juce::var()).toString().toStdString();
    if (phase.phaseSource != "measured_ir_fft")
        throw std::runtime_error("TapeDbPackage: unsupported phase_response.phase_source");

    const auto files = parsed.getProperty("files", juce::var());
    if (!files.isObject())
        throw std::runtime_error("TapeDbPackage: phase_response.files must be an object");
    const auto bulk = parsed.getProperty("bulk_delay_samples", juce::var());
    const auto aligned = parsed.getProperty("aligned_latency_samples", juce::var());
    if (!bulk.isObject() || !aligned.isObject())
        throw std::runtime_error("TapeDbPackage: phase response delay metadata must be objects");
    if (!parsed.getProperty("apparatus_calibration", juce::var()).isObject())
        throw std::runtime_error("TapeDbPackage: phase_response.apparatus_calibration must be an object");
    phase.apparatusCalibration = parsed.getProperty("apparatus_calibration", juce::var());

    const size_t expectedRecords = phase.levelsVu.size() * static_cast<size_t>(phase.frequencyBins);
    for (int channel = 0; channel < 2; ++channel)
    {
        const char* key = channel == 0 ? "l" : "r";
        phase.channelData[static_cast<size_t>(channel)].filename = requirePhaseSidecarFilename(files, key);
        phase.bulkDelaySamples[static_cast<size_t>(channel)] = requirePhaseFloatArray(bulk, key, phase.levelsVu.size());
        phase.alignedLatencySamples[static_cast<size_t>(channel)] = requirePhaseInteger(aligned, key, 0, phase.fftSize - 1);
        phase.channelData[static_cast<size_t>(channel)].records = loadPhaseSidecar(
            src,
            juce::String::fromUTF8(phase.channelData[static_cast<size_t>(channel)].filename.c_str(),
                                   static_cast<int>(phase.channelData[static_cast<size_t>(channel)].filename.size())),
            expectedRecords);
    }
    if (phase.channelData[0].filename == phase.channelData[1].filename)
        throw std::runtime_error("TapeDbPackage: left and right phase sidecars must be distinct files");
    phase.available = true;
}

} // namespace

struct PackageLoader
{
    static std::unique_ptr<TapeDbPackage> loadFromSource(const PackageSource& src, const juce::File& sourceLocation)
    {
    auto package = std::make_unique<TapeDbPackage>();
    package->packageDirectory = sourceLocation;

    // 1. Parse manifest.json
    const juce::String manifestName = "manifest.json";
    if (!src.exists(manifestName))
    {
        throw std::runtime_error("TapeDbPackage: manifest.json not found in: " +
                                 sourceLocation.getFullPathName().toStdString());
    }

    const juce::var manifest = src.parseJson(manifestName);
    if (!manifest.isObject())
    {
        throw std::runtime_error("TapeDbPackage: failed to parse manifest.json as JSON object in: " +
                                 sourceLocation.getFullPathName().toStdString());
    }

    const juce::String version = manifest["tape_database_version"].toString();
    if (version != "2.1.0")
    {
        throw std::runtime_error("TapeDbPackage: unsupported tape_database_version '" +
                                 version.toStdString() + "' (expected '2.1.0') in: " +
                                 src.describe(manifestName));
    }

    const juce::String saturationFile = "saturation_3d_lut.bin";
    const juce::String curvesFile = "curves_3d_fan.json";
    const juce::String hystPosFile = "lut_hysteresis_pos.bin";
    const juce::String hystNegFile = "lut_hysteresis_neg.bin";
    const juce::String noiseHissFile = "noise_tape_hiss_psd.bin";
    const juce::String noiseElectronicsFile = "noise_electronics_psd.bin";
    const juce::String wfPsdFile = "wow_flutter_psd.bin";
    const juce::String linearFile = "linear_frequency_response.json";
    const juce::String wallaceFile = "ir_wallace_linear.wav";

    auto moduleEnabled = [&](const char* name, bool legacyFallback) {
        if (auto modules = manifest["modules_included"]; modules.isObject() && modules.hasProperty(name))
            return static_cast<bool>(modules.getProperty(name, false));
        return legacyFallback;
    };

    const bool saturationEnabled = moduleEnabled("tape_3d_fan", src.exists(saturationFile) || src.exists(curvesFile));
    const bool hysteresisEnabled = moduleEnabled("hysteresis", src.exists(hystPosFile) && src.exists(hystNegFile));
    const bool noiseEnabled = moduleEnabled("noise_profile", src.exists(noiseHissFile) || src.exists(noiseElectronicsFile));
    const bool wowFlutterEnabled = moduleEnabled("wow_flutter", src.exists(wfPsdFile));
    const bool linearEnabled = moduleEnabled("linear_ir", src.exists(linearFile) || src.exists(wallaceFile));

    // 1.1. Device Profile
    if (auto dev = manifest["device_profile"]; dev.isObject())
    {
        package->profile.machineName = dev["machine_name"].toString().toStdString();
        package->profile.serialNumber = dev["serial_number"].toString().toStdString();
        package->profile.tapeFormulation = dev["tape_formulation"].toString().toStdString();
        package->profile.tapeSpeedIps = static_cast<double>(dev.getProperty("tape_speed_ips", 15.0));
        package->profile.eqStandard = dev.getProperty("eq_standard", "NAB").toString().toStdString();
        package->profile.audioInterface = dev["audio_interface"].toString().toStdString();
        package->profile.operatingSampleRateHz = static_cast<double>(dev.getProperty("operating_sample_rate_hz", 96000.0));
        package->profile.notes = dev["notes"].toString().toStdString();
    }

    // 1.2. Calibration Levels
    if (auto cal = manifest["calibration_levels"]; cal.isObject())
    {
        package->calibration.nominal0vuRmsDbfs = static_cast<float>(cal.getProperty("nominal_0vu_rms_dbfs", -13.3f));
        package->calibration.dac0vuRmsDbfs = static_cast<float>(cal.getProperty("dac_0vu_rms_dbfs", -12.0f));
        package->calibration.adc0vuPeakDbfs = static_cast<float>(cal.getProperty("adc_0vu_peak_dbfs", -18.0f));
        package->calibration.maxScaleHeadroomVu = static_cast<float>(cal.getProperty("max_scale_headroom_vu", 8.0f));
        package->calibration.maxPeakStressDbfs = static_cast<float>(cal.getProperty("max_peak_stress_dbfs", -3.5f));
        package->calibration.channelImbalanceDb = static_cast<float>(cal.getProperty("channel_imbalance_db", 0.0f));
    }

    // 1.3. Linear Model Metadata
    const auto lin = manifest["linear_model"];
    if (linearEnabled && lin.isObject())
    {
        package->azimuthDelayUs = static_cast<float>(lin.getProperty("azimuth_delay_us", 0.0f));
        package->azimuthPhase10kDeg = static_cast<float>(lin.getProperty("azimuth_phase_10k_deg", 0.0f));
        package->effectiveCutoffHzL = static_cast<float>(lin.getProperty("effective_cutoff_hz_l", 20000.0f));
        package->effectiveCutoffHzR = static_cast<float>(lin.getProperty("effective_cutoff_hz_r", 20000.0f));

        auto parseHeadBump = [](const juce::var& value, HeadBumpSpec& spec) {
            if (!value.isObject())
                return;
            spec.hasBump = static_cast<bool>(value.getProperty("has_bump", false));
            spec.centerFrequencyHz = static_cast<float>(value.getProperty("center_frequency_hz", 87.9f));
            spec.gainDb = static_cast<float>(value.getProperty("gain_db", 2.13f));
            spec.qFactor = static_cast<float>(value.getProperty("q_factor", 0.68f));

            auto extractCoefficients = [&](const char* key, std::vector<float>& target) {
                if (auto* values = value.getProperty(key, juce::var()).getArray())
                {
                    target.reserve(values->size());
                    for (const auto& item : *values)
                    {
                        const float coefficient = static_cast<float>(item);
                        if (!std::isfinite(coefficient))
                            throw std::runtime_error("TapeDbPackage: non-finite head-bump coefficient");
                        target.push_back(coefficient);
                    }
                }
            };
            extractCoefficients("b_coefficients", spec.bCoefficients);
            extractCoefficients("a_coefficients", spec.aCoefficients);
        };
        parseHeadBump(lin.getProperty("head_bump_biquad", juce::var()), package->headBump);
        parseHeadBump(lin.getProperty("head_bump_biquad_r", juce::var()), package->headBumpR);
        if (!lin.hasProperty("head_bump_biquad_r"))
            package->headBumpR = package->headBump;

        if (auto wff = lin["wallace_fir_filter"]; wff.isObject())
        {
            package->gapWidthUm = static_cast<float>(wff.getProperty("gap_width_um", 0.5f));
        }
    }

    // 1.4. Hysteresis Metadata
    const auto hyst = manifest["hysteresis_model"];
    if (hysteresisEnabled && hyst.isObject())
    {
        package->hysteresis.type = hyst.getProperty("type", "state_space_lut_jiles_atherton").toString().toStdString();
        package->hysteresis.testFrequencyHz = static_cast<float>(hyst.getProperty("test_frequency_hz", 315.0f));
        package->hysteresis.mol3pctHeadroomVu = static_cast<float>(hyst.getProperty("mol_3pct_thd_headroom_vu", 7.3f));
        package->hysteresis.molCalibrated = hyst.getProperty("thd_source", "unknown").toString() == "measured";

        if (auto* hRange = hyst.getProperty("input_h_range_am", juce::var()).getArray())
        {
            if (hRange->size() >= 2)
            {
                package->hysteresis.inputHRangeAm[0] = static_cast<float>((*hRange)[0]);
                package->hysteresis.inputHRangeAm[1] = static_cast<float>((*hRange)[1]);
            }
        }
        if (auto* mRange = hyst.getProperty("state_m_range_am", juce::var()).getArray())
        {
            if (mRange->size() >= 2)
            {
                package->hysteresis.stateMRangeAm[0] = static_cast<float>((*mRange)[0]);
                package->hysteresis.stateMRangeAm[1] = static_cast<float>((*mRange)[1]);
            }
        }
        if (auto* hRangeR = hyst.getProperty("input_h_range_am_r", juce::var()).getArray())
        {
            if (hRangeR->size() >= 2)
            {
                package->hysteresis.inputHRangeAmR[0] = static_cast<float>((*hRangeR)[0]);
                package->hysteresis.inputHRangeAmR[1] = static_cast<float>((*hRangeR)[1]);
            }
        }
        else
        {
            package->hysteresis.inputHRangeAmR[0] = package->hysteresis.inputHRangeAm[0];
            package->hysteresis.inputHRangeAmR[1] = package->hysteresis.inputHRangeAm[1];
        }
        bool hasExplicitMRangeR = false;
        if (auto* mRangeR = hyst.getProperty("state_m_range_am_r", juce::var()).getArray())
        {
            if (mRangeR->size() >= 2)
            {
                package->hysteresis.stateMRangeAmR[0] = static_cast<float>((*mRangeR)[0]);
                package->hysteresis.stateMRangeAmR[1] = static_cast<float>((*mRangeR)[1]);
                hasExplicitMRangeR = true;
            }
        }
        if (auto phys = hyst["physical_constants"]; phys.isObject())
        {
            package->hysteresis.msAm = static_cast<float>(phys.getProperty("ms_am", 350000.0f));
            package->hysteresis.aAm = static_cast<float>(phys.getProperty("a_am", 22000.0f));
            package->hysteresis.kAm = static_cast<float>(phys.getProperty("k_am", 4000.0f));
            package->hysteresis.cReversible = static_cast<float>(phys.getProperty("c_reversible", 0.202f));
            package->hysteresis.alphaCoupling = static_cast<float>(phys.getProperty("alpha_coupling", 0.0001f));
        }
        if (auto physR = hyst["physical_constants_r"]; physR.isObject())
        {
            package->hysteresis.msAmR = static_cast<float>(physR.getProperty("ms_am", package->hysteresis.msAm));
            package->hysteresis.aAmR = static_cast<float>(physR.getProperty("a_am", package->hysteresis.aAm));
            package->hysteresis.kAmR = static_cast<float>(physR.getProperty("k_am", package->hysteresis.kAm));
            package->hysteresis.cReversibleR = static_cast<float>(physR.getProperty("c_reversible", package->hysteresis.cReversible));
            package->hysteresis.alphaCouplingR = static_cast<float>(physR.getProperty("alpha_coupling", package->hysteresis.alphaCoupling));
            if (!hasExplicitMRangeR)
            {
                package->hysteresis.stateMRangeAmR[0] = -package->hysteresis.msAmR;
                package->hysteresis.stateMRangeAmR[1] = package->hysteresis.msAmR;
            }
            package->hysteresis.mol3pctHeadroomVuR = static_cast<float>(hyst.getProperty("mol_3pct_thd_headroom_vu_r", package->hysteresis.mol3pctHeadroomVu));
        }
        else
        {
            package->hysteresis.msAmR = package->hysteresis.msAm;
            package->hysteresis.aAmR = package->hysteresis.aAm;
            package->hysteresis.kAmR = package->hysteresis.kAm;
            package->hysteresis.cReversibleR = package->hysteresis.cReversible;
            package->hysteresis.alphaCouplingR = package->hysteresis.alphaCoupling;
            package->hysteresis.stateMRangeAmR[0] = package->hysteresis.stateMRangeAm[0];
            package->hysteresis.stateMRangeAmR[1] = package->hysteresis.stateMRangeAm[1];
            package->hysteresis.mol3pctHeadroomVuR = package->hysteresis.mol3pctHeadroomVu;
        }

        package->hysteresis.selectedFrequencyHz = static_cast<float>(hyst.getProperty("selected_frequency_hz", package->hysteresis.testFrequencyHz));
        package->hysteresis.lutSourceFrequencyHz = static_cast<float>(hyst.getProperty("lut_source_frequency_hz", 0.0f));
        const juce::String hystDataFile = "hysteresis_data.json";
        if (src.exists(hystDataFile))
        {
            const auto data = src.parseJson(hystDataFile);
            if (auto iterations = data["iterations"]; iterations.isObject())
            {
                auto readConstants = [&](const juce::var& source, bool right, HysteresisFrequencyModel& model) {
                    const auto phys = source.getProperty("physical_constants", juce::var());
                    model.msAmL = static_cast<float>(phys.getProperty("ms_am", package->hysteresis.msAm));
                    model.aAmL = static_cast<float>(phys.getProperty("a_am", package->hysteresis.aAm));
                    model.kAmL = static_cast<float>(phys.getProperty("k_am", package->hysteresis.kAm));
                    model.cReversibleL = static_cast<float>(phys.getProperty("c_reversible", package->hysteresis.cReversible));
                    model.alphaCouplingL = static_cast<float>(phys.getProperty("alpha_coupling", package->hysteresis.alphaCoupling));
                    model.mol3pctHeadroomVuL = static_cast<float>(source.getProperty("mol_3pct_thd_headroom_vu", package->hysteresis.mol3pctHeadroomVu));
                    if (right)
                    {
                        model.msAmR = static_cast<float>(phys.getProperty("ms_am", package->hysteresis.msAmR));
                        model.aAmR = static_cast<float>(phys.getProperty("a_am", package->hysteresis.aAmR));
                        model.kAmR = static_cast<float>(phys.getProperty("k_am", package->hysteresis.kAmR));
                        model.cReversibleR = static_cast<float>(phys.getProperty("c_reversible", package->hysteresis.cReversibleR));
                        model.alphaCouplingR = static_cast<float>(phys.getProperty("alpha_coupling", package->hysteresis.alphaCouplingR));
                        model.mol3pctHeadroomVuR = static_cast<float>(source.getProperty("mol_3pct_thd_headroom_vu", package->hysteresis.mol3pctHeadroomVuR));
                    }
                    else
                    {
                        model.msAmR = model.msAmL;
                        model.aAmR = model.aAmL;
                        model.kAmR = model.kAmL;
                        model.cReversibleR = model.cReversibleL;
                        model.alphaCouplingR = model.alphaCouplingL;
                        model.mol3pctHeadroomVuR = model.mol3pctHeadroomVuL;
                    }
                };

                for (auto& entry : iterations.getDynamicObject()->getProperties())
                {
                    if (!entry.value.isObject()) continue;
                    HysteresisFrequencyModel model;
                    model.frequencyHz = static_cast<float>(entry.value.getProperty("test_frequency_hz", entry.name.toString().getDoubleValue()));
                    model.valid = static_cast<bool>(entry.value.getProperty("success", true));
                    const auto leftEntry = entry.value.getProperty("hyst_l", entry.value);
                    const auto rightEntry = entry.value.getProperty("hyst_r", entry.value.getProperty("right", leftEntry));
                    readConstants(leftEntry, false, model);
                    readConstants(rightEntry, true, model);
                    if (model.valid && std::isfinite(model.frequencyHz) && model.frequencyHz > 0.0f)
                        package->hysteresis.frequencyModels.push_back(model);
                }
                std::sort(package->hysteresis.frequencyModels.begin(), package->hysteresis.frequencyModels.end(),
                          [](const auto& a, const auto& b) { return a.frequencyHz < b.frequencyHz; });
                package->hysteresis.multiFrequencyAvailable = package->hysteresis.frequencyModels.size() > 1;
            }
        }

        std::vector<float> declaredFrequencies;
        auto frequencyArray = hyst.getProperty("frequencies_hz", hyst.getProperty("available_frequencies_hz", juce::var()));
        if (auto* values = frequencyArray.getArray())
        {
            for (const auto& value : *values)
            {
                const float frequency = static_cast<float>(value);
                if (!(frequency > 0.0f) || !std::isfinite(frequency))
                    throw std::runtime_error("TapeDbPackage: invalid hysteresis frequency metadata");
                declaredFrequencies.push_back(frequency);
            }
        }
        std::sort(declaredFrequencies.begin(), declaredFrequencies.end());
        declaredFrequencies.erase(std::unique(declaredFrequencies.begin(), declaredFrequencies.end()),
                                  declaredFrequencies.end());

        auto hasFrequency = [](const std::vector<float>& frequencies, float target) {
            return std::any_of(frequencies.begin(), frequencies.end(), [&](float frequency) {
                return std::abs(frequency - target) <= std::max(1.0e-3f, target * 1.0e-4f);
            });
        };

        if (!declaredFrequencies.empty())
        {
            if (declaredFrequencies.size() > 1 && package->hysteresis.frequencyModels.empty())
                throw std::runtime_error("TapeDbPackage: multi-frequency hysteresis metadata has no valid iterations");
            for (const auto& model : package->hysteresis.frequencyModels)
            {
                if (!hasFrequency(declaredFrequencies, model.frequencyHz))
                    throw std::runtime_error("TapeDbPackage: hysteresis iteration frequency is not declared");
            }
            if (!hasFrequency(declaredFrequencies, package->hysteresis.selectedFrequencyHz))
                throw std::runtime_error("TapeDbPackage: selected hysteresis frequency is not declared");
        }

        if (package->hysteresis.lutSourceFrequencyHz > 0.0f)
        {
            if (!std::isfinite(package->hysteresis.lutSourceFrequencyHz) ||
                (!declaredFrequencies.empty() && !hasFrequency(declaredFrequencies, package->hysteresis.lutSourceFrequencyHz)))
                throw std::runtime_error("TapeDbPackage: hysteresis LUT source frequency is inconsistent");
            if (package->hysteresis.frequencyModels.size() == 1 &&
                !hasFrequency(std::vector<float>{package->hysteresis.frequencyModels.front().frequencyHz},
                              package->hysteresis.lutSourceFrequencyHz))
                throw std::runtime_error("TapeDbPackage: single-frequency hysteresis LUT source mismatch");
            if (package->hysteresis.frequencyModels.empty() &&
                !hasFrequency(std::vector<float>{package->hysteresis.testFrequencyHz},
                              package->hysteresis.lutSourceFrequencyHz))
                throw std::runtime_error("TapeDbPackage: legacy hysteresis LUT source mismatch");
        }
    }

    // 1.5. Noise Model Metadata
    const auto nm = manifest["noise_model"];
    if (noiseEnabled && nm.isObject())
    {
        package->noise.electronicsRmsDbfsL = static_cast<float>(nm.getProperty("electronics_rms_dbfs_l", -89.45f));
        package->noise.electronicsRmsDbfsR = static_cast<float>(nm.getProperty("electronics_rms_dbfs_r", -89.09f));
        package->noise.tapeRmsDbfsL = static_cast<float>(nm.getProperty("tape_rms_dbfs_l", -62.91f));
        package->noise.tapeRmsDbfsR = static_cast<float>(nm.getProperty("tape_rms_dbfs_r", -61.86f));
        package->noise.cleanHissRmsDbfs = static_cast<float>(nm.getProperty("clean_hiss_rms_dbfs", -64.0f));
        package->noise.snr0vuAWeightedL = static_cast<float>(nm.getProperty("snr_0vu_a_weighted_l", 60.0f));
        package->noise.snr0vuAWeightedR = static_cast<float>(nm.getProperty("snr_0vu_a_weighted_r", 60.0f));
        package->noise.provenance = nm.getProperty("provenance", "").toString().toStdString();
        if (auto qc = nm["qc"]; qc.isObject())
            package->noise.captureValid = qc.getProperty("status", "OK").toString() != "INVALID";
    }

    // 1.6. Wow & Flutter Metadata
    const auto wf = manifest["wow_flutter_model"];
    if (wowFlutterEnabled && wf.isObject())
    {
        package->wowFlutter.speedRatio = static_cast<double>(wf.getProperty("speed_ratio", 1.0));
        package->wowFlutter.azimuthSkewRmsUs = static_cast<float>(wf.getProperty("azimuth_skew_rms_us", 0.0f));
        package->wowFlutter.totalWfRmsPercentL = static_cast<float>(wf.getProperty("total_wf_rms_percent_l", 0.0f));
        package->wowFlutter.totalWfRmsPercentR = static_cast<float>(wf.getProperty("total_wf_rms_percent_r", 0.0f));
        package->wowFlutter.wowRmsPercentL = static_cast<float>(wf.getProperty("wow_rms_percent_l", 0.0f));
        package->wowFlutter.wowRmsPercentR = static_cast<float>(wf.getProperty("wow_rms_percent_r", 0.0f));
        package->wowFlutter.flutterRmsPercentL = static_cast<float>(wf.getProperty("flutter_rms_percent_l", 0.0f));
        package->wowFlutter.flutterRmsPercentR = static_cast<float>(wf.getProperty("flutter_rms_percent_r", 0.0f));
        package->wowFlutter.peakWfPercentL = static_cast<float>(wf.getProperty("peak_wf_percent_l", 0.0f));
        package->wowFlutter.peakWfPercentR = static_cast<float>(wf.getProperty("peak_wf_percent_r", 0.0f));
        package->wowFlutter.measurementValidL = static_cast<bool>(wf.getProperty("channel_measurement_valid_l", true));
        package->wowFlutter.measurementValidR = static_cast<bool>(wf.getProperty("channel_measurement_valid_r", true));
        package->wowFlutter.fallbackApplied = static_cast<bool>(wf.getProperty("fallback_applied", false));
        package->wowFlutter.fallbackSourceChannel = wf.getProperty("fallback_source_channel", "").toString().toStdString();
        if (auto qc = wf["qc"]; qc.isObject())
            package->wowFlutter.captureValid = qc.getProperty("status", "OK").toString() != "INVALID";
        if (!static_cast<bool>(wf.getProperty("skew_valid", true)))
            package->wowFlutter.azimuthSkewRmsUs = 0.0f;

        if (auto* peaksArr = wf.getProperty("discrete_spectral_peaks", juce::var()).getArray())
        {
            for (const auto& peakVar : *peaksArr)
            {
                if (!peakVar.isObject()) continue;
                DiscreteSpectralPeak peak;
                peak.frequencyHz = static_cast<float>(peakVar.getProperty("frequency_hz", 0.0f));
                peak.amplitudeDb = static_cast<float>(peakVar.getProperty("amplitude_db", 0.0f));
                peak.component = peakVar.getProperty("component", "").toString().toStdString();
                package->wowFlutter.discretePeaks.push_back(std::move(peak));
            }
        }
    }

    // 2. Load saturation_3d_lut.bin when the module is included.
    if (saturationEnabled)
    {
        if (!src.exists(saturationFile) && !src.exists(curvesFile))
        {
            throw std::runtime_error("TapeDbPackage: saturation module has neither saturation_3d_lut.bin nor curves_3d_fan.json");
        }

        if (src.exists(saturationFile))
        {
            constexpr int64_t kExpectedSatSize = 33300;
            if (src.getSize(saturationFile) != kExpectedSatSize)
            {
                throw std::runtime_error("TapeDbPackage: invalid saturation_3d_lut.bin size: expected " +
                                         std::to_string(kExpectedSatSize) + " bytes, got " +
                                         std::to_string(src.getSize(saturationFile)));
            }

            const juce::MemoryBlock satMb = src.readBytes(saturationFile);
            if (static_cast<int64_t>(satMb.getSize()) != kExpectedSatSize)
            {
                throw std::runtime_error("TapeDbPackage: failed to read saturation_3d_lut.bin");
            }

            const auto* rawPtr = static_cast<const uint8_t*>(satMb.getData());
            SaturationHeader header{};
            std::memcpy(&header, rawPtr, sizeof(header));

            if (header.magic[0] != 'T' || header.magic[1] != '3' || header.magic[2] != 'D' || header.magic[3] != 'F')
            {
                throw std::runtime_error("TapeDbPackage: invalid magic header in saturation_3d_lut.bin (expected 'T3DF')");
            }

            if (header.nLevels != 64 || header.nFreqs != 128)
            {
                throw std::runtime_error("TapeDbPackage: unexpected grid dimensions in saturation_3d_lut.bin: " +
                                         std::to_string(header.nLevels) + "x" + std::to_string(header.nFreqs) +
                                         " (expected 64x128)");
            }

            if (!std::isfinite(header.levelMin) || !std::isfinite(header.levelMax) ||
                std::abs(header.levelMin - (-24.0f)) > 1e-4f || std::abs(header.levelMax - 12.0f) > 1e-4f)
            {
                throw std::runtime_error("TapeDbPackage: unexpected level range in saturation_3d_lut.bin: [" +
                                         std::to_string(header.levelMin) + ", " + std::to_string(header.levelMax) +
                                         "] (expected [-24.0, +12.0])");
            }

            package->saturation3d.nLevels = header.nLevels;
            package->saturation3d.nFreqs = header.nFreqs;
            package->saturation3d.levelMin = header.levelMin;
            package->saturation3d.levelMax = header.levelMax;

            package->saturation3d.gridFreqs.resize(header.nFreqs);
            std::memcpy(package->saturation3d.gridFreqs.data(),
                        rawPtr + sizeof(header),
                        header.nFreqs * sizeof(float));

            const size_t matrixElements = static_cast<size_t>(header.nLevels) * header.nFreqs;
            package->saturation3d.deltaMatrix.resize(matrixElements);
            std::memcpy(package->saturation3d.deltaMatrix.data(),
                        rawPtr + sizeof(header) + (header.nFreqs * sizeof(float)),
                        matrixElements * sizeof(float));
            ensureFiniteValues(package->saturation3d.gridFreqs, "saturation frequency grid");
            ensureFiniteValues(package->saturation3d.deltaMatrix, "saturation delta matrix");
        }
    }

    // 3. Load Hysteresis state-space LUTs (512x512 float32 = 1,048,576 bytes each)
    if (hysteresisEnabled)
    {
        constexpr size_t kHystTableSize = 512 * 512;
        package->hysteresis.lutPos = loadRawFloatVector(src, hystPosFile, kHystTableSize, "Hysteresis Pos LUT");
        package->hysteresis.lutNeg = loadRawFloatVector(src, hystNegFile, kHystTableSize, "Hysteresis Neg LUT");
        package->hysteresis.lutPosR = loadOptionalRawFloatVector(src, "lut_hysteresis_r_pos.bin", kHystTableSize, "Hysteresis Right Pos LUT");
        package->hysteresis.lutNegR = loadOptionalRawFloatVector(src, "lut_hysteresis_r_neg.bin", kHystTableSize, "Hysteresis Right Neg LUT");
        if (package->hysteresis.lutPosR.empty() != package->hysteresis.lutNegR.empty())
            throw std::runtime_error("TapeDbPackage: incomplete right-channel hysteresis LUT pair");
        package->hysteresis.hasRightChannel = !package->hysteresis.lutPosR.empty() && !package->hysteresis.lutNegR.empty();
    }

    if (noiseEnabled)
    {
        constexpr size_t kNoisePsdSize = 2048;
        package->noise.noiseTapeHissPsd = loadRawFloatVector(src, noiseHissFile, kNoisePsdSize, "Tape Hiss PSD");
        package->noise.noiseElectronicsPsd = loadRawFloatVector(src, noiseElectronicsFile, kNoisePsdSize, "Electronics PSD");
        package->noise.noiseTapeHissPsdL = loadOptionalRawFloatVector(src, "noise_tape_hiss_psd_l.bin", kNoisePsdSize, "Tape Hiss Left PSD");
        package->noise.noiseTapeHissPsdR = loadOptionalRawFloatVector(src, "noise_tape_hiss_psd_r.bin", kNoisePsdSize, "Tape Hiss Right PSD");
        package->noise.noiseElectronicsPsdL = loadOptionalRawFloatVector(src, "noise_electronics_psd_l.bin", kNoisePsdSize, "Electronics Left PSD");
        package->noise.noiseElectronicsPsdR = loadOptionalRawFloatVector(src, "noise_electronics_psd_r.bin", kNoisePsdSize, "Electronics Right PSD");

        if (src.exists("noise_profile.json"))
        {
            const auto noiseJson = src.parseJson("noise_profile.json");
            auto tape = noiseJson["tape_noise"];
            auto electronics = noiseJson["electronics_noise"];
            package->noise.tapePsdMeasuredL = tape.isObject() && static_cast<bool>(tape.getProperty("success", false)) && tape.hasProperty("spectrum_dbfs_l");
            package->noise.tapePsdMeasuredR = tape.isObject() && static_cast<bool>(tape.getProperty("success", false)) && tape.hasProperty("spectrum_dbfs_r");
            package->noise.electronicsPsdMeasuredL = electronics.isObject() && static_cast<bool>(electronics.getProperty("success", false)) && electronics.hasProperty("spectrum_dbfs_l");
            package->noise.electronicsPsdMeasuredR = electronics.isObject() && static_cast<bool>(electronics.getProperty("success", false)) && electronics.hasProperty("spectrum_dbfs_r");
        }
    }

    if (wowFlutterEnabled)
    {
        constexpr size_t kWfPsdSize = 4096;
        package->wowFlutter.wowFlutterPsd = loadRawFloatVector(src, wfPsdFile, kWfPsdSize, "Wow/Flutter PSD");
        package->wowFlutter.wowFlutterPsdL = loadOptionalRawFloatVector(src, "wow_flutter_psd_l.bin", kWfPsdSize, "Wow/Flutter Left PSD");
        package->wowFlutter.wowFlutterPsdR = loadOptionalRawFloatVector(src, "wow_flutter_psd_r.bin", kWfPsdSize, "Wow/Flutter Right PSD");

        if (src.exists("wow_flutter_data.json"))
        {
            const auto wfData = src.parseJson("wow_flutter_data.json");
            auto extract = [](const juce::var& value, std::vector<float>& output) {
                if (auto* array = value.getArray())
                {
                    output.reserve(array->size());
                    for (const auto& item : *array)
                    {
                        const float sample = static_cast<float>(item);
                        if (!std::isfinite(sample))
                            throw std::runtime_error("TapeDbPackage: non-finite wow/flutter trajectory value");
                        output.push_back(sample);
                    }
                }
            };
            extract(wfData.getProperty("plot_speed_fluc_pct_l", wfData["res_l"]["plot_speed_fluc_pct"]), package->wowFlutter.speedTrajectoryL);
            extract(wfData.getProperty("plot_speed_fluc_pct_r", wfData["res_r"]["plot_speed_fluc_pct"]), package->wowFlutter.speedTrajectoryR);
            if (!package->wowFlutter.measurementValidL && package->wowFlutter.measurementValidR)
                package->wowFlutter.speedTrajectoryL = package->wowFlutter.speedTrajectoryR;
            if (!package->wowFlutter.measurementValidR && package->wowFlutter.measurementValidL)
                package->wowFlutter.speedTrajectoryR = package->wowFlutter.speedTrajectoryL;
            if (auto* times = wfData.getProperty("plot_t", juce::var()).getArray(); times && times->size() > 1)
            {
                const double start = static_cast<double>((*times)[0]);
                const double end = static_cast<double>((*times)[times->size() - 1]);
                if (end > start)
                    package->wowFlutter.trajectorySampleRate = static_cast<double>(times->size() - 1) / (end - start);
            }
        }
    }

    // 5. Load Wallace Minimum-Phase FIR when present; magnitude-only packages do not need it.
    if (linearEnabled)
    {
        if (!src.exists(wallaceFile) && !src.exists(linearFile))
        {
            throw std::runtime_error("TapeDbPackage: linear module has neither ir_wallace_linear.wav nor linear_frequency_response.json");
        }

        if (src.exists(wallaceFile))
        {
            juce::AudioFormatManager formatManager;
            formatManager.registerBasicFormats();
            const juce::MemoryBlock wavMb = src.readBytes(wallaceFile);
            std::unique_ptr<juce::AudioFormatReader> reader(
                formatManager.createReaderFor(std::make_unique<juce::MemoryInputStream>(wavMb, false)));
            if (!reader)
            {
                throw std::runtime_error("TapeDbPackage: failed to decode WAV file: " +
                                         src.describe(wallaceFile));
            }

            if (reader->lengthInSamples != 128)
            {
                throw std::runtime_error("TapeDbPackage: unexpected tap count in ir_wallace_linear.wav: " +
                                         std::to_string(reader->lengthInSamples) + " (expected 128 taps)");
            }

            juce::AudioBuffer<float> tempBuffer(1, 128);
            reader->read(&tempBuffer, 0, 128, 0, true, false);
            package->wallaceFirTaps.resize(128);
            const float* readPtr = tempBuffer.getReadPointer(0);
            std::copy(readPtr, readPtr + 128, package->wallaceFirTaps.begin());
            ensureFiniteValues(package->wallaceFirTaps, "Wallace left FIR");

            const juce::String wavFileR = "ir_wallace_linear_r.wav";
            if (src.exists(wavFileR))
            {
                const juce::MemoryBlock wavMbR = src.readBytes(wavFileR);
                std::unique_ptr<juce::AudioFormatReader> readerR(
                    formatManager.createReaderFor(std::make_unique<juce::MemoryInputStream>(wavMbR, false)));
                if (!readerR || readerR->lengthInSamples != 128)
                    throw std::runtime_error("TapeDbPackage: invalid right Wallace WAV");
                juce::AudioBuffer<float> tempBufferR(1, 128);
                readerR->read(&tempBufferR, 0, 128, 0, true, false);
                const float* readPtrR = tempBufferR.getReadPointer(0);
                package->wallaceFirTapsR.assign(readPtrR, readPtrR + 128);
                ensureFiniteValues(package->wallaceFirTapsR, "Wallace right FIR");
            }
            else
                package->wallaceFirTapsR = package->wallaceFirTaps;
        }
    }

    // 6. Load curves_3d_fan.json Ground Truth curves (optional / test verification)
    if (saturationEnabled && src.exists(curvesFile))
    {
        const juce::var parsedCurves = src.parseJson(curvesFile);
        if (parsedCurves.isObject())
        {
            package->groundTruthCurves.name = parsedCurves.getProperty("name", "").toString().toStdString();
            package->groundTruthCurves.sampleRate = static_cast<int>(parsedCurves.getProperty("sample_rate", 96000));

            if (auto* lvls = parsedCurves.getProperty("levels_vu", juce::var()).getArray())
            {
                package->groundTruthCurves.levelsVu.reserve(lvls->size());
                for (const auto& v : *lvls)
                    package->groundTruthCurves.levelsVu.push_back(static_cast<float>(v));
            }

            if (auto* freqs = parsedCurves.getProperty("frequencies", juce::var()).getArray())
            {
                package->groundTruthCurves.frequencies.reserve(freqs->size());
                for (const auto& f : *freqs)
                    package->groundTruthCurves.frequencies.push_back(static_cast<float>(f));
            }

            if (auto* stepsArr = parsedCurves.getProperty("steps", juce::var()).getArray())
            {
                for (const auto& stepVar : *stepsArr)
                {
                    if (!stepVar.isObject()) continue;
                    GroundTruthFanStep step;
                    step.stepIndex = static_cast<int>(stepVar.getProperty("step_index", 0));
                    step.levelVu = static_cast<float>(stepVar.getProperty("level_vu", 0.0f));
                    step.cutoff3dbHz = static_cast<float>(stepVar.getProperty("cutoff_3db_hz", 0.0f));
                    step.cutoff6dbHz = static_cast<float>(stepVar.getProperty("cutoff_6db_hz", 0.0f));
                    step.resp10kDb = static_cast<float>(stepVar.getProperty("resp_10k_db", 0.0f));
                    step.resp15kDb = static_cast<float>(stepVar.getProperty("resp_15k_db", 0.0f));
                    step.comp15kDb = static_cast<float>(stepVar.getProperty("comp_15k_db", 0.0f));

                    // Prefer smoothed curves for level-aligned, artifact-free DSP simulation
                    const juce::var smoothedObj = stepVar.getProperty("smoothed", juce::var());

                    auto extractFloatArray = [](const juce::var& v, std::vector<float>& target) {
                        if (auto* arr = v.getArray())
                        {
                            target.reserve(arr->size());
                            for (const auto& item : *arr)
                                target.push_back(static_cast<float>(item));
                        }
                    };

                    // 1. Left Channel (Smoothed preferred, fallback to raw)
                    if (smoothedObj.isObject() && smoothedObj.hasProperty("mag_l_norm"))
                        extractFloatArray(smoothedObj.getProperty("mag_l_norm", juce::var()), step.magLeftNorm);
                    else if (stepVar.hasProperty("smooth_6_mag_l_norm"))
                        extractFloatArray(stepVar.getProperty("smooth_6_mag_l_norm", juce::var()), step.magLeftNorm);
                    else if (stepVar.hasProperty("mag_l_norm"))
                        extractFloatArray(stepVar.getProperty("mag_l_norm", juce::var()), step.magLeftNorm);
                    else if (stepVar.hasProperty("mag_l"))
                        extractFloatArray(stepVar.getProperty("mag_l", juce::var()), step.magLeftNorm);

                    // 2. Right Channel (Smoothed preferred, fallback to raw)
                    if (smoothedObj.isObject() && smoothedObj.hasProperty("mag_r_norm"))
                        extractFloatArray(smoothedObj.getProperty("mag_r_norm", juce::var()), step.magRightNorm);
                    else if (stepVar.hasProperty("smooth_6_mag_r_norm"))
                        extractFloatArray(stepVar.getProperty("smooth_6_mag_r_norm", juce::var()), step.magRightNorm);
                    else if (stepVar.hasProperty("mag_r_norm"))
                        extractFloatArray(stepVar.getProperty("mag_r_norm", juce::var()), step.magRightNorm);
                    else if (stepVar.hasProperty("mag_r"))
                        extractFloatArray(stepVar.getProperty("mag_r", juce::var()), step.magRightNorm);

                    // 3. Stereo Average (Smoothed preferred, fallback to raw)
                    if (smoothedObj.isObject() && smoothedObj.hasProperty("mag_s_norm"))
                        extractFloatArray(smoothedObj.getProperty("mag_s_norm", juce::var()), step.magStereoNorm);
                    else if (stepVar.hasProperty("smooth_6_mag_s_norm"))
                        extractFloatArray(stepVar.getProperty("smooth_6_mag_s_norm", juce::var()), step.magStereoNorm);
                    else if (stepVar.hasProperty("mag_s_norm"))
                        extractFloatArray(stepVar.getProperty("mag_s_norm", juce::var()), step.magStereoNorm);
                    else if (stepVar.hasProperty("mag_stereo"))
                        extractFloatArray(stepVar.getProperty("mag_stereo", juce::var()), step.magStereoNorm);

                    // Cross-channel fallback guarantees both channels are populated
                    if (step.magLeftNorm.empty() && !step.magStereoNorm.empty())
                        step.magLeftNorm = step.magStereoNorm;
                    if (step.magRightNorm.empty() && !step.magStereoNorm.empty())
                        step.magRightNorm = step.magStereoNorm;
                    if (step.magStereoNorm.empty() && !step.magLeftNorm.empty())
                        step.magStereoNorm = step.magLeftNorm;

                    if (auto* irArr = stepVar.getProperty("ir_stereo", juce::var()).getArray())
                    {
                        step.irStereo.reserve(irArr->size());
                        for (const auto& ir : *irArr)
                            step.irStereo.push_back(static_cast<float>(ir));
                    }
                    if (auto* irLeftArr = stepVar.getProperty("ir_l", juce::var()).getArray())
                    {
                        step.irLeft.reserve(irLeftArr->size());
                        for (const auto& ir : *irLeftArr)
                            step.irLeft.push_back(static_cast<float>(ir));
                    }
                    if (auto* irRightArr = stepVar.getProperty("ir_r", juce::var()).getArray())
                    {
                        step.irRight.reserve(irRightArr->size());
                        for (const auto& ir : *irRightArr)
                            step.irRight.push_back(static_cast<float>(ir));
                    }
                    if (auto* irDeltaLeftArr = stepVar.getProperty("ir_delta_l", juce::var()).getArray())
                    {
                        step.irDeltaLeft.reserve(irDeltaLeftArr->size());
                        for (const auto& ir : *irDeltaLeftArr)
                            step.irDeltaLeft.push_back(static_cast<float>(ir));
                    }
                    if (auto* irDeltaRightArr = stepVar.getProperty("ir_delta_r", juce::var()).getArray())
                    {
                        step.irDeltaRight.reserve(irDeltaRightArr->size());
                        for (const auto& ir : *irDeltaRightArr)
                            step.irDeltaRight.push_back(static_cast<float>(ir));
                    }

                    package->groundTruthCurves.steps.push_back(std::move(step));
                }
            }
            package->hasGroundTruth = true;
        }
    }

    // 7. Load linear_frequency_response.json High-Resolution Linear Master curves
    if (linearEnabled && src.exists(linearFile))
    {
        const juce::var parsedLin = src.parseJson(linearFile);
        if (!parsedLin.isObject())
            throw std::runtime_error("TapeDbPackage: failed to parse linear_frequency_response.json");

        package->linearResponse.available = true;
        package->linearResponse.referenceLevelVu = static_cast<float>(parsedLin.getProperty("linear_reference_vu", -2.0f));

        auto extractFloatArray = [](const juce::var& v, std::vector<float>& target, const char* context) {
            if (auto* arr = v.getArray())
            {
                target.reserve(arr->size());
                for (const auto& item : *arr)
                {
                    const float value = static_cast<float>(item);
                    if (!std::isfinite(value))
                        throw std::runtime_error(std::string("TapeDbPackage: non-finite linear response value in ") + context);
                    target.push_back(value);
                }
            }
        };

        extractFloatArray(parsedLin.getProperty("freqs", juce::var()), package->linearResponse.freqs, "freqs");

        const juce::var smoothedObj = parsedLin.getProperty("smoothed", juce::var());
        const bool useSmoothed = smoothedObj.isObject() && smoothedObj.hasProperty("magnitude_db_l");
        const juce::var& magnitudeObj = useSmoothed ? smoothedObj : parsedLin;
        extractFloatArray(magnitudeObj.getProperty("magnitude_db_l", juce::var()), package->linearResponse.magnitudeDbL, "magnitude_db_l");
        extractFloatArray(magnitudeObj.getProperty("magnitude_db_r", juce::var()), package->linearResponse.magnitudeDbR, "magnitude_db_r");
        package->linearResponse.cutoffHzL = static_cast<float>(magnitudeObj.getProperty("cutoff_hz_l", 20000.0f));
        package->linearResponse.cutoffHzR = static_cast<float>(magnitudeObj.getProperty("cutoff_hz_r", 20000.0f));
        package->linearResponse.rippleDbL = static_cast<float>(magnitudeObj.getProperty("ripple_db_l", 0.0f));
        package->linearResponse.rippleDbR = static_cast<float>(magnitudeObj.getProperty("ripple_db_r", 0.0f));

        extractFloatArray(parsedLin.getProperty("ir_linear_l", juce::var()), package->linearResponse.irLinearL, "ir_linear_l");
        extractFloatArray(parsedLin.getProperty("ir_linear_r", juce::var()), package->linearResponse.irLinearR, "ir_linear_r");

        if (package->linearResponse.freqs.empty() || package->linearResponse.magnitudeDbL.empty())
            throw std::runtime_error("TapeDbPackage: linear response is missing frequency or magnitude data");
        if (package->linearResponse.magnitudeDbR.empty())
            package->linearResponse.magnitudeDbR = package->linearResponse.magnitudeDbL;
        if (package->linearResponse.magnitudeDbL.size() != package->linearResponse.freqs.size() ||
            package->linearResponse.magnitudeDbR.size() != package->linearResponse.freqs.size())
            throw std::runtime_error("TapeDbPackage: linear frequency/magnitude array length mismatch");
        if (std::adjacent_find(package->linearResponse.freqs.begin(), package->linearResponse.freqs.end(),
                               [](float a, float b) { return a >= b; }) != package->linearResponse.freqs.end() ||
            !(package->linearResponse.freqs.front() >= 0.0f))
            throw std::runtime_error("TapeDbPackage: linear frequency grid is not strictly increasing");

        const juce::var provenance = manifest["linear_model"]["magnitude_provenance"];
        package->linearResponse.irLinearConsistentL = static_cast<bool>(parsedLin.getProperty(
            "ir_linear_consistent_with_magnitude_l",
            provenance.getProperty("ir_linear_consistent_with_magnitude_l", true)));
        package->linearResponse.irLinearConsistentR = static_cast<bool>(parsedLin.getProperty(
            "ir_linear_consistent_with_magnitude_r",
            provenance.getProperty("ir_linear_consistent_with_magnitude_r", true)));

        const juce::var hcObj = parsedLin.getProperty("head_contour", juce::var());
        if (hcObj.isObject())
        {
            auto parseSnake = [](const juce::var& obj, HeadContourSnakeSpec& s) {
                if (!obj.isObject()) return;
                s.snakeDetected = static_cast<bool>(obj.getProperty("snake_detected", false));
                s.dominantBumpHz = static_cast<float>(obj.getProperty("dominant_bump_hz", 0.0f));
                s.dominantBumpDb = static_cast<float>(obj.getProperty("dominant_bump_db", 0.0f));
                s.numPeaks = static_cast<int>(obj.getProperty("num_peaks", 0));
                s.numDips = static_cast<int>(obj.getProperty("num_dips", 0));
                s.avgRipplePeriodHz = static_cast<float>(obj.getProperty("avg_ripple_period_hz", 0.0f));
                s.effectivePoleDimMm = static_cast<float>(obj.getProperty("effective_pole_dim_mm", 0.0f));
                s.peakToPeakRippleDb = static_cast<float>(obj.getProperty("peak_to_peak_ripple_db", 0.0f));
            };
            parseSnake(hcObj.getProperty("left", juce::var()), package->linearResponse.snakeL);
            parseSnake(hcObj.getProperty("right", juce::var()), package->linearResponse.snakeR);
        }
    }

    // 8. Optional measured phase sidecar. Legacy packages remain magnitude-only.
    loadOptionalPhaseResponse(src, package->phaseResponse);

    if (src.exists("volterra_ir.json"))
    {
        const auto parsed = src.parseJson("volterra_ir.json");
        if (parsed.isObject() && parsed.getProperty("schema", "").toString() == "tapedb.volterra_ir.v1")
        {
            package->volterra.sourceSampleRateHz = static_cast<double>(parsed.getProperty("source_sample_rate_hz", 96000.0));
            package->volterra.maxFrequencyHz = static_cast<float>(parsed.getProperty("max_frequency_hz", 20000.0f));
            if (auto* range = parsed.getProperty("input_range_vu", juce::var()).getArray(); range && range->size() >= 2)
            {
                package->volterra.minLevelVu = static_cast<float>((*range)[0]);
                package->volterra.maxLevelVu = static_cast<float>((*range)[1]);
            }
            if (auto channels = parsed["channels"]; channels.isObject())
            {
                auto loadKernel = [&](const juce::var& channel, const char* key) {
                    const auto name = channel.getProperty(key, "").toString();
                    if (name.contains("/") || name.contains("\\"))
                        throw std::runtime_error("TapeDbPackage: invalid Volterra kernel path");
                    return name.isEmpty() ? std::vector<float>{} : loadVariableFloatVector(src, name);
                };
                package->volterra.h2Left = loadKernel(channels["left"], "h2");
                package->volterra.h3Left = loadKernel(channels["left"], "h3");
                package->volterra.h2Right = loadKernel(channels["right"], "h2");
                package->volterra.h3Right = loadKernel(channels["right"], "h3");
                if (package->volterra.h2Right.empty()) package->volterra.h2Right = package->volterra.h2Left;
                if (package->volterra.h3Right.empty()) package->volterra.h3Right = package->volterra.h3Left;
                auto allFinite = [](const std::vector<float>& values) {
                    return std::all_of(values.begin(), values.end(), [](float value) { return std::isfinite(value); });
                };
                if (!allFinite(package->volterra.h2Left) || !allFinite(package->volterra.h3Left) ||
                    !allFinite(package->volterra.h2Right) || !allFinite(package->volterra.h3Right))
                    throw std::runtime_error("TapeDbPackage: non-finite Volterra kernel value");
                package->volterra.available = !package->volterra.h2Left.empty() && !package->volterra.h3Left.empty();
            }
        }
    }

    return package;
    }
};

std::unique_ptr<TapeDbPackage> TapeDbPackage::loadFromDirectory(const juce::File& packageDir)
{
    if (!packageDir.exists())
    {
        throw std::runtime_error("TapeDbPackage: package directory does not exist: " +
                                 packageDir.getFullPathName().toStdString());
    }

    if (!packageDir.isDirectory())
    {
        throw std::runtime_error("TapeDbPackage: specified package path is not a directory: " +
                                 packageDir.getFullPathName().toStdString());
    }

    DirectorySource src(packageDir);
    return PackageLoader::loadFromSource(src, packageDir);
}

std::unique_ptr<TapeDbPackage> TapeDbPackage::loadFromZipMemory(const juce::MemoryBlock& zipBytes,
                                                                const juce::File& sourceFile)
{
    ZipMemorySource src(zipBytes, sourceFile);
    return PackageLoader::loadFromSource(src, sourceFile);
}

std::unique_ptr<TapeDbPackage> TapeDbPackage::loadFromTpdb(const juce::File& tpdbFile,
                                                           const LicenseManager& licenseManager)
{
    const auto header = LicenseManager::inspectTpdbHeader(tpdbFile);
    if (!header.valid)
        throw std::runtime_error("TapeDbPackage: invalid or unreadable .tpdb header: " +
                                 tpdbFile.getFullPathName().toStdString());

    juce::MemoryBlock zipBytes;
    struct ScopeWipe {
        juce::MemoryBlock& mb;
        ~ScopeWipe()
        {
            if (mb.getSize() > 0 && mb.getData() != nullptr)
                crypto_wipe(mb.getData(), mb.getSize());
        }
    } wipeGuard{zipBytes};

    std::string err;
    if (header.isFree)
    {
        if (!LicenseManager::extractFreeTpdbToZipMemory(tpdbFile, zipBytes, err))
            throw std::runtime_error("TapeDbPackage: " + err);
        return loadFromZipMemory(zipBytes, tpdbFile);
    }

    const auto keyOpt = licenseManager.getProfileKey(header.profileId);
    if (!keyOpt.has_value())
        throw std::runtime_error("TapeDbPackage: profile '" + header.profileId + "' is locked (no valid .cifrolic license).");

    if (!LicenseManager::decryptTpdbToZipMemory(tpdbFile, *keyOpt, zipBytes, err))
        throw std::runtime_error("TapeDbPackage: " + err);

    return loadFromZipMemory(zipBytes, tpdbFile);
}

} // namespace tapedb
