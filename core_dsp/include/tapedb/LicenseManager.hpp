#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace tapedb
{

struct TpdbHeaderInfo
{
    bool valid{false};
    bool isFree{false};
    std::string profileId;
    std::string displayName;
    std::string machineName;
    std::string tapeFormulation;
    double tapeSpeedIps{15.0};
    std::string eqStandard{"NAB"};
};

struct LoadedLicenseInfo
{
    std::string licenseId;
    int64_t expiresUtc{0};
    std::vector<std::string> unlockedProfiles;
};

class LicenseManager
{
public:
    LicenseManager();
    ~LicenseManager();

    // Returns stable 32-byte machine HWID hash (BLAKE2b-256).
    std::array<uint8_t, 32> getMachineHwidHash() const;
    std::string getMachineHwidPrefixHex() const;

    // Returns "CIFRO1-<base64url(hwid_prefix_8 || pk_machine_32)>" for Telegram bot activation.
    std::string getMachineCode() const;

    // Scans standard preset/license directories for *.cifrolic files and loads valid keys.
    void reloadLicenses();

    // Imports and verifies a single .cifrolic file, copying it to app data if valid.
    bool importLicenseFile(const juce::File& file, std::string& outError);

    // Extracts and verifies an embedded CLIC license footer from a combined .tpdb file.
    bool importEmbeddedLicenseFromTpdb(const juce::File& tpdbFile, std::string& outError);

    // Checks if a profile_id is unlocked by any loaded valid license.
    bool isProfileUnlocked(const std::string& profileId) const;

    // Returns unwrapped 32-byte K_profile if unlocked.
    std::optional<std::array<uint8_t, 32>> getProfileKey(const std::string& profileId) const;

    std::vector<LoadedLicenseInfo> getLoadedLicenses() const;

    // Reads unencrypted preview metadata from a .tpdb file.
    static TpdbHeaderInfo inspectTpdbHeader(const juce::File& tpdbFile);

    // Decrypts a .tpdb file into an in-memory ZIP buffer using K_profile.
    static bool decryptTpdbToZipMemory(const juce::File& tpdbFile,
                                       const std::array<uint8_t, 32>& profileKey,
                                       juce::MemoryBlock& outZipBytes,
                                       std::string& outError);

    // Extracts an unencrypted free/demo .tpdb file ("free": true) into an in-memory ZIP buffer.
    static bool extractFreeTpdbToZipMemory(const juce::File& tpdbFile,
                                           juce::MemoryBlock& outZipBytes,
                                           std::string& outError);

private:
    bool loadOrCreateMachineKeypair();
    bool loadOrCreateChallenge();
    bool checkAndUpdateMonotonicClock(int64_t issuedUtc, std::string& outError);
    bool tryLoadLicenseFile(const juce::File& file, std::string& outError);
    bool tryLoadLicenseFromMemory(const juce::MemoryBlock& licBytes, std::string& outError);

    std::array<uint8_t, 32> hwidHash_{};
    std::array<uint8_t, 32> skMachine_{};
    std::array<uint8_t, 32> pkMachine_{};
    std::array<uint8_t, 8> pendingChallenge_{};
    bool keysReady_{false};

    std::map<std::string, std::array<uint8_t, 32>> profileKeys_;
    std::vector<LoadedLicenseInfo> loadedLicenses_;
};

} // namespace tapedb
