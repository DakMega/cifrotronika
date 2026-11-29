#include "TestHarness.hpp"
#include <tapedb/TapeDbPackage.hpp>
#include <tapedb/LinearMasterFir.hpp>
#include <tapedb/TapeEngine.hpp>
#include <juce_core/juce_core.h>
#include <cmath>
#include <cstdlib>

namespace {

juce::File getDocumentsDir()
{
    if (const char* envDir = std::getenv("TAPEDB_TEST_DIR"))
    {
        juce::File dir(envDir);
        if (dir.isDirectory())
            return dir;
    }
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
}

juce::var readManifest(const juce::File& packageDir)
{
    return juce::JSON::parse(packageDir.getChildFile("manifest.json"));
}

} // namespace

// =========================================================================
// Test Case 1: Ingestion of Fostex_R8_Ampex_457_156789.tapedb
// =========================================================================
TEST_CASE(TestPackageParser, TestCase1_Ingestion_Fostex_R8)
{
    juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    EXPECT_TRUE(pkgDir.isDirectory());

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;
    const auto manifest = readManifest(pkgDir);
    const auto bump = manifest["linear_model"]["head_bump_biquad"];

    // 1. Device Profile assertions
    const auto& profile = package->getProfile();
    EXPECT_EQ(profile.machineName, "Fostex R8");
    EXPECT_EQ(profile.tapeFormulation, "Ampex 457");
    EXPECT_NEAR(profile.tapeSpeedIps, 15.0, 0.01);
    EXPECT_EQ(profile.eqStandard, "NAB");
    EXPECT_NEAR(profile.operatingSampleRateHz, 96000.0, 1.0);

    // 2. Calibration Levels assertions
    const auto& cal = package->getCalibration();
    EXPECT_NEAR(cal.nominal0vuRmsDbfs, static_cast<float>(manifest["calibration_levels"].getProperty("nominal_0vu_rms_dbfs", 0.0)), 1.0e-5f);
    EXPECT_NEAR(cal.maxScaleHeadroomVu, static_cast<float>(manifest["calibration_levels"].getProperty("max_scale_headroom_vu", 0.0)), 1.0e-5f);

    // 3. Head Bump Filter assertions
    const auto& headBump = package->getHeadBump();
    EXPECT_TRUE(headBump.hasBump);
    EXPECT_NEAR(headBump.centerFrequencyHz, static_cast<float>(bump.getProperty("center_frequency_hz", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.qFactor, static_cast<float>(bump.getProperty("q_factor", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.gainDb, static_cast<float>(bump.getProperty("gain_db", 0.0)), 1.0e-5f);

    // 4. Azimuth Delay assertion
    EXPECT_NEAR(package->getAzimuthDelayUs(), static_cast<float>(manifest["linear_model"].getProperty("azimuth_delay_us", 0.0)), 1.0e-5f);

    // 5. Wallace Linear FIR Filter assertion
    const auto& firTaps = package->getWallaceFirTaps();
    EXPECT_EQ(firTaps.size(), static_cast<size_t>(128));
    float sumEnergy = 0.0f;
    for (float tap : firTaps)
        sumEnergy += std::abs(tap);
    EXPECT_TRUE(sumEnergy > 0.01f);

    // 6. 3D Saturation LUT assertions
    const auto& sat3d = package->getSaturation3d();
    EXPECT_EQ(sat3d.nLevels, static_cast<uint32_t>(64));
    EXPECT_EQ(sat3d.nFreqs, static_cast<uint32_t>(128));
    EXPECT_NEAR(sat3d.levelMin, -24.0f, 0.01f);
    EXPECT_NEAR(sat3d.levelMax, 12.0f, 0.01f);
    EXPECT_EQ(sat3d.gridFreqs.size(), static_cast<size_t>(128));
    EXPECT_EQ(sat3d.deltaMatrix.size(), static_cast<size_t>(64 * 128));

    // 7. Hysteresis Model assertions
    const auto& hyst = package->getHysteresis();
    EXPECT_EQ(hyst.lutPos.size(), static_cast<size_t>(512 * 512));
    EXPECT_EQ(hyst.lutNeg.size(), static_cast<size_t>(512 * 512));
    EXPECT_NEAR(hyst.mol3pctHeadroomVu, static_cast<float>(manifest["hysteresis_model"].getProperty("mol_3pct_thd_headroom_vu", 0.0)), 1.0e-5f);

    // 8. Noise & Modulation Vectors
    EXPECT_EQ(package->getNoiseTapeHissPsd().size(), static_cast<size_t>(2048));
    EXPECT_EQ(package->getNoiseElectronicsPsd().size(), static_cast<size_t>(2048));
    EXPECT_EQ(package->getWowFlutterPsd().size(), static_cast<size_t>(4096));
}

// =========================================================================
// Test Case 2: Ingestion of Электроника-004_Ampex_457.tapedb
// =========================================================================
TEST_CASE(TestPackageParser, TestCase2_Ingestion_Elektronika004_Ampex457)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8("Электроника-004_Ampex_457.tapedb"));
    EXPECT_TRUE(pkgDir.isDirectory());

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;
    const auto manifest = readManifest(pkgDir);
    const auto bump = manifest["linear_model"]["head_bump_biquad"];

    const auto& profile = package->getProfile();
    EXPECT_EQ(profile.machineName, "Электроника-004");
    EXPECT_EQ(profile.tapeFormulation, "Ampex 457");
    EXPECT_EQ(profile.eqStandard, "CCIR");

    const auto& headBump = package->getHeadBump();
    EXPECT_TRUE(headBump.hasBump);
    EXPECT_NEAR(headBump.centerFrequencyHz, static_cast<float>(bump.getProperty("center_frequency_hz", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.gainDb, static_cast<float>(bump.getProperty("gain_db", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.qFactor, static_cast<float>(bump.getProperty("q_factor", 0.0)), 1.0e-5f);

    EXPECT_NEAR(package->getAzimuthDelayUs(), static_cast<float>(manifest["linear_model"].getProperty("azimuth_delay_us", 0.0)), 1.0e-5f);

    const auto& sat3d = package->getSaturation3d();
    EXPECT_EQ(sat3d.nLevels, static_cast<uint32_t>(64));
    EXPECT_EQ(sat3d.nFreqs, static_cast<uint32_t>(128));
    EXPECT_EQ(sat3d.deltaMatrix.size(), static_cast<size_t>(64 * 128));

    const auto& hyst = package->getHysteresis();
    EXPECT_EQ(hyst.lutPos.size(), static_cast<size_t>(512 * 512));
    EXPECT_NEAR(hyst.mol3pctHeadroomVu, static_cast<float>(manifest["hysteresis_model"].getProperty("mol_3pct_thd_headroom_vu", 0.0)), 1.0e-5f);
    EXPECT_EQ(package->getWallaceFirTaps().size(), static_cast<size_t>(128));
}

// =========================================================================
// Test Case 3: Ingestion of Электроника-004_BASF_LP35.tapedb
// =========================================================================
TEST_CASE(TestPackageParser, TestCase3_Ingestion_Elektronika004_BASF_LP35)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8("Электроника-004_BASF_LP35.tapedb"));
    EXPECT_TRUE(pkgDir.isDirectory());

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;
    const auto manifest = readManifest(pkgDir);
    const auto bump = manifest["linear_model"]["head_bump_biquad"];

    const auto& profile = package->getProfile();
    EXPECT_EQ(profile.machineName, "Электроника-004");
    EXPECT_EQ(profile.tapeFormulation, "BASF LP35");
    EXPECT_EQ(profile.eqStandard, "CCIR");

    const auto& cal = package->getCalibration();
    EXPECT_NEAR(cal.nominal0vuRmsDbfs, static_cast<float>(manifest["calibration_levels"].getProperty("nominal_0vu_rms_dbfs", 0.0)), 1.0e-5f);

    const auto& headBump = package->getHeadBump();
    EXPECT_TRUE(headBump.hasBump);
    EXPECT_NEAR(headBump.centerFrequencyHz, static_cast<float>(bump.getProperty("center_frequency_hz", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.gainDb, static_cast<float>(bump.getProperty("gain_db", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.qFactor, static_cast<float>(bump.getProperty("q_factor", 0.0)), 1.0e-5f);

    EXPECT_NEAR(package->getAzimuthDelayUs(), static_cast<float>(manifest["linear_model"].getProperty("azimuth_delay_us", 0.0)), 1.0e-5f);
    EXPECT_EQ(package->getWallaceFirTaps().size(), static_cast<size_t>(128));
    EXPECT_EQ(package->getSaturation3d().deltaMatrix.size(), static_cast<size_t>(64 * 128));
    EXPECT_EQ(package->getHysteresis().lutPos.size(), static_cast<size_t>(512 * 512));
    EXPECT_NEAR(package->getHysteresis().mol3pctHeadroomVu, static_cast<float>(manifest["hysteresis_model"].getProperty("mol_3pct_thd_headroom_vu", 0.0)), 1.0e-5f);
}

// =========================================================================
// Test Case 4: Ingestion of Электроника-004_TDK_LX.tapedb
// =========================================================================
TEST_CASE(TestPackageParser, TestCase4_Ingestion_Elektronika004_TDK_LX)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8("Электроника-004_TDK_LX.tapedb"));
    EXPECT_TRUE(pkgDir.isDirectory());

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;
    const auto manifest = readManifest(pkgDir);
    const auto bump = manifest["linear_model"]["head_bump_biquad"];

    const auto& profile = package->getProfile();
    EXPECT_EQ(profile.machineName, "Электроника-004");
    EXPECT_EQ(profile.tapeFormulation, "TDK LX");
    EXPECT_EQ(profile.eqStandard, "NAB");

    const auto& cal = package->getCalibration();
    EXPECT_NEAR(cal.nominal0vuRmsDbfs, static_cast<float>(manifest["calibration_levels"].getProperty("nominal_0vu_rms_dbfs", 0.0)), 1.0e-5f);

    const auto& headBump = package->getHeadBump();
    EXPECT_TRUE(headBump.hasBump);
    EXPECT_NEAR(headBump.centerFrequencyHz, static_cast<float>(bump.getProperty("center_frequency_hz", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.gainDb, static_cast<float>(bump.getProperty("gain_db", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.qFactor, static_cast<float>(bump.getProperty("q_factor", 0.0)), 1.0e-5f);

    EXPECT_NEAR(package->getAzimuthDelayUs(), static_cast<float>(manifest["linear_model"].getProperty("azimuth_delay_us", 0.0)), 1.0e-5f);
    EXPECT_EQ(package->getWallaceFirTaps().size(), static_cast<size_t>(128));
    EXPECT_EQ(package->getSaturation3d().deltaMatrix.size(), static_cast<size_t>(64 * 128));
    EXPECT_EQ(package->getHysteresis().lutPos.size(), static_cast<size_t>(512 * 512));
    EXPECT_NEAR(package->getHysteresis().mol3pctHeadroomVu, static_cast<float>(manifest["hysteresis_model"].getProperty("mol_3pct_thd_headroom_vu", 0.0)), 1.0e-5f);
}

// =========================================================================
// Test Case 5: Ingestion of Электроника-004_Свема_Тип_А_4409-6Б.tapedb
// =========================================================================
TEST_CASE(TestPackageParser, TestCase5_Ingestion_Elektronika004_Svema)
{
    juce::File pkgDir = getDocumentsDir().getChildFile(juce::String::fromUTF8("Электроника-004_Свема_Тип_А_4409-6Б.tapedb"));
    EXPECT_TRUE(pkgDir.isDirectory());

    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;
    const auto manifest = readManifest(pkgDir);
    const auto bump = manifest["linear_model"]["head_bump_biquad"];

    const auto& profile = package->getProfile();
    EXPECT_EQ(profile.machineName, "Электроника-004");
    EXPECT_EQ(profile.tapeFormulation, "Свема Тип А 4409-6Б");
    EXPECT_EQ(profile.eqStandard, "NAB");

    const auto& cal = package->getCalibration();
    EXPECT_NEAR(cal.nominal0vuRmsDbfs, static_cast<float>(manifest["calibration_levels"].getProperty("nominal_0vu_rms_dbfs", 0.0)), 1.0e-5f);

    const auto& headBump = package->getHeadBump();
    EXPECT_TRUE(headBump.hasBump);
    EXPECT_NEAR(headBump.centerFrequencyHz, static_cast<float>(bump.getProperty("center_frequency_hz", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.gainDb, static_cast<float>(bump.getProperty("gain_db", 0.0)), 1.0e-5f);
    EXPECT_NEAR(headBump.qFactor, static_cast<float>(bump.getProperty("q_factor", 0.0)), 1.0e-5f);

    EXPECT_NEAR(package->getAzimuthDelayUs(), static_cast<float>(manifest["linear_model"].getProperty("azimuth_delay_us", 0.0)), 1.0e-5f);
    EXPECT_EQ(package->getWallaceFirTaps().size(), static_cast<size_t>(128));
    EXPECT_EQ(package->getSaturation3d().deltaMatrix.size(), static_cast<size_t>(64 * 128));
    EXPECT_EQ(package->getHysteresis().lutPos.size(), static_cast<size_t>(512 * 512));
    EXPECT_NEAR(package->getHysteresis().mol3pctHeadroomVu, static_cast<float>(manifest["hysteresis_model"].getProperty("mol_3pct_thd_headroom_vu", 0.0)), 1.0e-5f);
}

// =========================================================================
// Test Case 6: Negative test — non-existent directory
// =========================================================================
TEST_CASE(TestPackageParser, TestCase6_Negative_NonExistentDirectory)
{
    juce::File nonExistentDir = getDocumentsDir().getChildFile("Non_Existent_Package_999999.tapedb");
    EXPECT_FALSE(nonExistentDir.exists());

    bool handledSafely = false;
    try {
        auto pkg = tapedb::TapeDbPackage::loadFromDirectory(nonExistentDir);
        if (pkg == nullptr) {
            handledSafely = true;
        }
    } catch (const std::exception&) {
        handledSafely = true;
    }

    EXPECT_TRUE(handledSafely);
}

// =========================================================================
// Test Case 7: Negative test — missing manifest.json
// =========================================================================
TEST_CASE(TestPackageParser, TestCase7_Negative_MissingManifest)
{
    juce::File tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("tapedb_test_missing_manifest_" + juce::String(juce::Random::getSystemRandom().nextInt()));
    tempDir.createDirectory();

    // Verify manifest.json does NOT exist in tempDir
    juce::File manifestFile = tempDir.getChildFile("manifest.json");
    EXPECT_FALSE(manifestFile.existsAsFile());

    bool handledSafely = false;
    try {
        auto pkg = tapedb::TapeDbPackage::loadFromDirectory(tempDir);
        if (pkg == nullptr) {
            handledSafely = true;
        }
    } catch (const std::exception&) {
        handledSafely = true;
    }

    tempDir.deleteRecursively();
    EXPECT_TRUE(handledSafely);
}

// =========================================================================
// Test Case 8: Negative test — corrupt binary file (wrong magic or truncated)
// =========================================================================
TEST_CASE(TestPackageParser, TestCase8_Negative_CorruptBinaryFile)
{
    juce::File tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("tapedb_test_corrupt_" + juce::String(juce::Random::getSystemRandom().nextInt()));
    tempDir.createDirectory();

    // 1. Create a minimal manifest pointing to files
    juce::String minimalManifest = R"({
      "tape_database_version": "2.1.0",
      "device_profile": { "machine_name": "Test", "tape_formulation": "Test", "tape_speed_ips": 15.0, "eq_standard": "NAB", "operating_sample_rate_hz": 96000 },
      "linear_model": {
        "azimuth_delay_us": 0.0,
        "head_bump_biquad": { "has_bump": false, "center_frequency_hz": 100.0, "gain_db": 0.0, "q_factor": 0.7 },
        "wallace_fir_filter": { "filename": "ir_wallace_linear.wav", "length_taps": 128 }
      },
      "fan_3d_model": {
        "files": { "saturation_3d_lut_bin": "saturation_3d_lut.bin" }
      },
      "hysteresis_model": {
        "files": { "lut_pos": "lut_hysteresis_pos.bin", "lut_neg": "lut_hysteresis_neg.bin" }
      },
      "noise_model": {
        "files": { "noise_tape_hiss_psd": "noise_tape_hiss_psd.bin", "noise_electronics_psd": "noise_electronics_psd.bin" }
      },
      "wow_flutter_model": {
        "files": { "wow_flutter_psd": "wow_flutter_psd.bin" }
      }
    })";

    tempDir.getChildFile("manifest.json").replaceWithText(minimalManifest);

    // 2. Create corrupted saturation_3d_lut.bin with INVALID magic ("FAIL" instead of "T3DF")
    juce::File corruptLut = tempDir.getChildFile("saturation_3d_lut.bin");
    std::vector<char> corruptData(33300, 0);
    corruptData[0] = 'F'; corruptData[1] = 'A'; corruptData[2] = 'I'; corruptData[3] = 'L';
    corruptLut.replaceWithData(corruptData.data(), corruptData.size());

    bool detectedWrongMagic = false;
    try {
        auto pkg = tapedb::TapeDbPackage::loadFromDirectory(tempDir);
        if (pkg == nullptr) {
            detectedWrongMagic = true;
        }
    } catch (const std::exception&) {
        detectedWrongMagic = true;
    }
    EXPECT_TRUE(detectedWrongMagic);

    // 3. Test truncated file length (e.g. 100 bytes instead of 33,300)
    std::vector<char> truncatedData(100, 0);
    truncatedData[0] = 'T'; truncatedData[1] = '3'; truncatedData[2] = 'D'; truncatedData[3] = 'F';
    corruptLut.replaceWithData(truncatedData.data(), truncatedData.size());

    bool detectedTruncated = false;
    try {
        auto pkg = tapedb::TapeDbPackage::loadFromDirectory(tempDir);
        if (pkg == nullptr) {
            detectedTruncated = true;
        }
    } catch (const std::exception&) {
        detectedTruncated = true;
    }
    EXPECT_TRUE(detectedTruncated);

    tempDir.deleteRecursively();
}

// =========================================================================
// Test Case 9: Binary table value sanity check
// =========================================================================
TEST_CASE(TestPackageParser, TestCase9_BinaryTableValueSanityCheck)
{
    juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    // 1. Sanity check 3D Saturation Frequency Grid
    const auto& sat3d = package->getSaturation3d();
    EXPECT_EQ(sat3d.gridFreqs.size(), static_cast<size_t>(128));

    bool isStrictlyMonotonic = true;
    bool hasNoNaNsOrInfs = true;
    for (size_t i = 0; i < sat3d.gridFreqs.size(); ++i) {
        float f = sat3d.gridFreqs[i];
        if (std::isnan(f) || std::isinf(f)) {
            hasNoNaNsOrInfs = false;
        }
        if (i > 0 && sat3d.gridFreqs[i] <= sat3d.gridFreqs[i - 1]) {
            isStrictlyMonotonic = false;
        }
    }
    EXPECT_TRUE(hasNoNaNsOrInfs);
    EXPECT_TRUE(isStrictlyMonotonic);

    EXPECT_NEAR(sat3d.gridFreqs.front(), 20.0f, 2.0f);
    EXPECT_NEAR(sat3d.gridFreqs.back(), 24000.0f, 1000.0f);

    // 2. Sanity check Level Range
    EXPECT_NEAR(sat3d.levelMin, -24.0f, 0.001f);
    EXPECT_NEAR(sat3d.levelMax, 12.0f, 0.001f);
    EXPECT_TRUE(sat3d.levelMin < sat3d.levelMax);

    // 3. Sanity check Delta Matrix Values
    EXPECT_EQ(sat3d.deltaMatrix.size(), static_cast<size_t>(sat3d.nLevels * sat3d.nFreqs));
    bool deltaMatrixFinite = true;
    for (float val : sat3d.deltaMatrix) {
        if (std::isnan(val) || std::isinf(val)) {
            deltaMatrixFinite = false;
            break;
        }
    }
    EXPECT_TRUE(deltaMatrixFinite);

    // Row 0 corresponds to L = -24 VU baseline where delta gains must be ~0.0 dB
    for (size_t fIdx = 0; fIdx < sat3d.nFreqs; ++fIdx) {
        float delta0 = sat3d.deltaMatrix[0 * sat3d.nFreqs + fIdx];
        EXPECT_NEAR(delta0, 0.0f, 0.1f);
    }

    // Protection of low frequencies: for frequencies < 100 Hz, delta must be near 0 dB across all levels
    for (size_t lIdx = 0; lIdx < sat3d.nLevels; ++lIdx) {
        float deltaBass = sat3d.deltaMatrix[lIdx * sat3d.nFreqs + 0]; // 20 Hz
        EXPECT_NEAR(deltaBass, 0.0f, 1.2f);
    }

    // 4. Sanity check Hysteresis Tables
    const auto& hyst = package->getHysteresis();
    bool hystFinite = true;
    for (float val : hyst.lutPos) {
        if (std::isnan(val) || std::isinf(val)) { hystFinite = false; break; }
    }
    for (float val : hyst.lutNeg) {
        if (std::isnan(val) || std::isinf(val)) { hystFinite = false; break; }
    }
    EXPECT_TRUE(hystFinite);

    // 5. Sanity check PSD and Noise Tables
    const auto& hiss = package->getNoiseTapeHissPsd();
    const auto& elect = package->getNoiseElectronicsPsd();
    const auto& wf = package->getWowFlutterPsd();
    EXPECT_EQ(hiss.size(), static_cast<size_t>(2048));
    EXPECT_EQ(elect.size(), static_cast<size_t>(2048));
    EXPECT_EQ(wf.size(), static_cast<size_t>(4096));

    bool psdNonNegativeAndFinite = true;
    for (float v : hiss) {
        if (std::isnan(v) || std::isinf(v) || v < 0.0f) psdNonNegativeAndFinite = false;
    }
    for (float v : elect) {
        if (std::isnan(v) || std::isinf(v) || v < 0.0f) psdNonNegativeAndFinite = false;
    }
    for (float v : wf) {
        if (std::isnan(v) || std::isinf(v)) psdNonNegativeAndFinite = false;
    }
    EXPECT_TRUE(psdNonNegativeAndFinite);

    // 6. Sanity check Wallace FIR Taps
    const auto& firTaps = package->getWallaceFirTaps();
    EXPECT_EQ(firTaps.size(), static_cast<size_t>(128));
    bool firFinite = true;
    for (float tap : firTaps) {
        if (std::isnan(tap) || std::isinf(tap)) firFinite = false;
    }
    EXPECT_TRUE(firFinite);
}

TEST_CASE(TestPackageParser, ModernLinearResponseUsesCoherentSmoothedMetadata)
{
    juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    const auto parsed = juce::JSON::parse(pkgDir.getChildFile("linear_frequency_response.json"));
    const auto smoothed = parsed["smoothed"];
    const auto& linear = package->getLinearResponse();
    EXPECT_FALSE(linear.irLinearConsistentL);
    EXPECT_FALSE(linear.irLinearConsistentR);
    EXPECT_NEAR(linear.cutoffHzL, static_cast<float>(smoothed.getProperty("cutoff_hz_l", 0.0)), 1.0e-3f);
    EXPECT_NEAR(linear.cutoffHzR, static_cast<float>(smoothed.getProperty("cutoff_hz_r", 0.0)), 1.0e-3f);
    EXPECT_NEAR(linear.rippleDbL, static_cast<float>(smoothed.getProperty("ripple_db_l", 0.0)), 1.0e-3f);
    EXPECT_NEAR(linear.rippleDbR, static_cast<float>(smoothed.getProperty("ripple_db_r", 0.0)), 1.0e-3f);
    EXPECT_TRUE(package->hasSaturation3d());
    EXPECT_TRUE(package->hasHysteresis());
    EXPECT_TRUE(package->hasNoise());
    EXPECT_TRUE(package->hasWowFlutter());
    EXPECT_TRUE(package->hasWallace());
    const auto manifest = readManifest(pkgDir);
    EXPECT_NEAR(package->getHeadBumpR().centerFrequencyHz,
                static_cast<float>(manifest["linear_model"]["head_bump_biquad_r"].getProperty("center_frequency_hz", 0.0)),
                1.0e-3f);
}

TEST_CASE(TestPackageParser, InconsistentMeasuredIrIsNotActivated)
{
    juce::File pkgDir = getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb");
    auto package = tapedb::TapeDbPackage::loadFromDirectory(pkgDir);
    EXPECT_TRUE(package != nullptr);
    if (!package) return;

    tapedb::LinearMasterFir fir;
    fir.prepare(package->getProfile().operatingSampleRateHz, 512, 2);
    fir.loadFromPackage(*package, false);
    EXPECT_TRUE(fir.isLoaded());
    EXPECT_FALSE(fir.isUsingMeasuredIr());
}

TEST_CASE(TestPackageParser, ModuleAwareLoadingAcceptsPartialPackages)
{
    juce::File tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("tapedb_test_partial_" + juce::String(juce::Random::getSystemRandom().nextInt()));
    tempDir.createDirectory();

    const juce::String emptyManifest = R"({
      "tape_database_version": "2.1.0",
      "device_profile": { "machine_name": "Partial", "operating_sample_rate_hz": 96000 },
      "modules_included": {
        "gain_calibration": false,
        "noise_profile": false,
        "wow_flutter": false,
        "linear_ir": false,
        "hysteresis": false,
        "tape_3d_fan": false,
        "plots_pool": false,
        "raw_captures": false
      }
    })";
    EXPECT_TRUE(tempDir.getChildFile("manifest.json").replaceWithText(emptyManifest));

    auto emptyPackage = tapedb::TapeDbPackage::loadFromDirectory(tempDir);
    EXPECT_TRUE(emptyPackage != nullptr);
    if (emptyPackage)
    {
        EXPECT_FALSE(emptyPackage->hasLinearResponse());
        EXPECT_FALSE(emptyPackage->hasSaturation3d());
        EXPECT_FALSE(emptyPackage->hasHysteresis());
        EXPECT_FALSE(emptyPackage->hasNoise());
        EXPECT_FALSE(emptyPackage->hasWowFlutter());
        EXPECT_FALSE(emptyPackage->hasWallace());

        auto fullPackage = tapedb::TapeDbPackage::loadFromDirectory(
            getDocumentsDir().getChildFile("Fostex_R8_Ampex_457_156789.tapedb"));
        EXPECT_TRUE(fullPackage != nullptr);
        if (fullPackage)
        {
            tapedb::TapeEngine engine;
            engine.prepare(tapedb::ProcessConfig{96000.0, 512, 2});
            engine.loadPreset(*fullPackage, false);
            EXPECT_TRUE(engine.getLatencySamples() > 0);
            engine.loadPreset(*emptyPackage, false);
            EXPECT_EQ(engine.getLatencySamples(), 0);
        }
    }

    const juce::String linearManifest = R"({
      "tape_database_version": "2.1.0",
      "device_profile": { "machine_name": "LinearOnly", "operating_sample_rate_hz": 96000 },
      "modules_included": {
        "noise_profile": false,
        "wow_flutter": false,
        "linear_ir": true,
        "hysteresis": false,
        "tape_3d_fan": false
      }
    })";
    const juce::String linearResponse = R"({
      "linear_reference_vu": -2.0,
      "freqs": [0.0, 1000.0, 20000.0],
      "magnitude_db_l": [0.0, 0.0, -1.0],
      "magnitude_db_r": [0.0, 0.0, -1.2],
      "ir_linear_consistent_with_magnitude_l": false,
      "ir_linear_consistent_with_magnitude_r": false,
      "cutoff_hz_l": 18000.0,
      "cutoff_hz_r": 17900.0,
      "ripple_db_l": 0.1,
      "ripple_db_r": 0.2
    })";
    EXPECT_TRUE(tempDir.getChildFile("manifest.json").replaceWithText(linearManifest));
    EXPECT_TRUE(tempDir.getChildFile("linear_frequency_response.json").replaceWithText(linearResponse));

    auto linearPackage = tapedb::TapeDbPackage::loadFromDirectory(tempDir);
    EXPECT_TRUE(linearPackage != nullptr);
    if (linearPackage)
    {
        EXPECT_TRUE(linearPackage->hasLinearResponse());
        EXPECT_FALSE(linearPackage->hasWallace());
        EXPECT_FALSE(linearPackage->hasSaturation3d());
        EXPECT_FALSE(linearPackage->hasHysteresis());
        EXPECT_FALSE(linearPackage->hasNoise());
        EXPECT_FALSE(linearPackage->hasWowFlutter());
    }

    tempDir.deleteRecursively();
}

TEST_CASE(TestPackageParser, HysteresisRejectsLutSourceFrequencyMismatch)
{
    juce::File tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("tapedb_test_hyst_provenance_" + juce::String(juce::Random::getSystemRandom().nextInt()));
    tempDir.createDirectory();

    const juce::String manifest = R"({
      "tape_database_version": "2.1.0",
      "device_profile": { "machine_name": "HystOnly", "operating_sample_rate_hz": 96000 },
      "modules_included": {
        "noise_profile": false,
        "wow_flutter": false,
        "linear_ir": false,
        "hysteresis": true,
        "tape_3d_fan": false
      },
      "hysteresis_model": {
        "test_frequency_hz": 100.0,
        "selected_frequency_hz": 100.0,
        "lut_source_frequency_hz": 315.0,
        "frequencies_hz": [100.0]
      }
    })";
    EXPECT_TRUE(tempDir.getChildFile("manifest.json").replaceWithText(manifest));

    const std::vector<float> zeros(512 * 512, 0.0f);
    EXPECT_TRUE(tempDir.getChildFile("lut_hysteresis_pos.bin").replaceWithData(zeros.data(), zeros.size() * sizeof(float)));
    EXPECT_TRUE(tempDir.getChildFile("lut_hysteresis_neg.bin").replaceWithData(zeros.data(), zeros.size() * sizeof(float)));

    bool rejected = false;
    try
    {
        auto package = tapedb::TapeDbPackage::loadFromDirectory(tempDir);
        rejected = package == nullptr;
    }
    catch (const std::exception&)
    {
        rejected = true;
    }
    EXPECT_TRUE(rejected);

    const juce::String correctedManifest = R"({
      "tape_database_version": "2.1.0",
      "device_profile": { "machine_name": "HystOnly", "operating_sample_rate_hz": 96000 },
      "modules_included": {
        "noise_profile": false,
        "wow_flutter": false,
        "linear_ir": false,
        "hysteresis": true,
        "tape_3d_fan": false
      },
      "hysteresis_model": {
        "test_frequency_hz": 100.0,
        "selected_frequency_hz": 100.0,
        "lut_source_frequency_hz": 100.0,
        "frequencies_hz": [100.0, 315.0]
      }
    })";
    const juce::String singleValidIteration = R"({
      "iterations": {
        "100.0": {
          "test_frequency_hz": 100.0,
          "success": true,
          "physical_constants": {
            "ms_am": 300000.0,
            "a_am": 22000.0,
            "k_am": 5000.0,
            "c_reversible": 0.2,
            "alpha_coupling": 0.001
          }
        }
      }
    })";
    EXPECT_TRUE(tempDir.getChildFile("manifest.json").replaceWithText(correctedManifest));
    EXPECT_TRUE(tempDir.getChildFile("hysteresis_data.json").replaceWithText(singleValidIteration));
    auto package = tapedb::TapeDbPackage::loadFromDirectory(tempDir);
    EXPECT_TRUE(package != nullptr);
    if (package)
    {
        EXPECT_TRUE(package->hasHysteresis());
        EXPECT_EQ(package->getHysteresis().frequencyModels.size(), static_cast<size_t>(1));
        EXPECT_FALSE(package->getHysteresis().multiFrequencyAvailable);
    }

    tempDir.deleteRecursively();
}
