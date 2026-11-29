#include "tapedb/LicenseManager.hpp"

extern "C" {
#include "monocypher.h"
#include "monocypher-ed25519.h"
}

#include <cstring>
#include <ctime>
#include <sstream>
#include <iomanip>

#if JUCE_MAC
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <sys/sysctl.h>
#include <unistd.h>
#endif

#if JUCE_WINDOWS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#if !JUCE_WINDOWS
#include <sys/stat.h>
#endif

#include <cstdlib>

namespace tapedb
{

namespace
{

// Ed25519 public key of the cifrotronika-bot (replace with your own via generate_keys.py if rotated)
constexpr std::array<uint8_t, 32> kBotSignPublicKey = {
    0x4c, 0x0d, 0x8e, 0xc6, 0xac, 0xe7, 0xb1, 0x83,
    0x2e, 0xee, 0xaa, 0x2a, 0x39, 0x0b, 0x44, 0x65,
    0xd4, 0x15, 0xab, 0x05, 0xa6, 0x10, 0x27, 0xae,
    0x2d, 0x2e, 0x0e, 0x1d, 0x7d, 0x85, 0x54, 0x2e
};

uint16_t readUint16LE(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readUint32LE(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::string toHex(const uint8_t* data, size_t len)
{
    std::ostringstream oss;
    oss << std::hex << std::setfill('0');
    for (size_t i = 0; i < len; ++i)
        oss << std::setw(2) << static_cast<unsigned>(data[i]);
    return oss.str();
}

std::string base64UrlEncode(const uint8_t* data, size_t len)
{
    juce::String b64 = juce::Base64::toBase64(data, len);
    b64 = b64.replaceCharacter('+', '-').replaceCharacter('/', '_').trimCharactersAtEnd("=");
    return b64.toStdString();
}

bool base64UrlDecode(const std::string& input, juce::MemoryBlock& out)
{
    juce::String s(input);
    s = s.replaceCharacter('-', '+').replaceCharacter('_', '/');
    while ((s.length() % 4) != 0)
        s += "=";
    juce::MemoryOutputStream mos(out, false);
    return juce::Base64::convertFromBase64(mos, s);
}

std::string getRawPlatformMachineId()
{
#if JUCE_MAC
    io_registry_entry_t ioRegistryRoot = IORegistryEntryFromPath(kIOMainPortDefault, "IOService:/");
    if (ioRegistryRoot != MACH_PORT_NULL)
    {
        CFTypeRef uuidCf = IORegistryEntryCreateCFProperty(ioRegistryRoot,
                                                           CFSTR(kIOPlatformUUIDKey),
                                                           kCFAllocatorDefault,
                                                           0);
        IOObjectRelease(ioRegistryRoot);
        if (uuidCf != nullptr)
        {
            std::string result;
            if (CFGetTypeID(uuidCf) == CFStringGetTypeID())
            {
                char buf[256] = {};
                if (CFStringGetCString(static_cast<CFStringRef>(uuidCf), buf, sizeof(buf), kCFStringEncodingUTF8))
                    result = buf;
            }
            CFRelease(uuidCf);
            if (!result.empty())
                return result;
        }
    }
#elif JUCE_WINDOWS
    const juce::String guid = juce::WindowsRegistry::getValue(
        "HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Cryptography\\MachineGuid", "");
    if (guid.isNotEmpty())
        return guid.toStdString();
#elif JUCE_LINUX
    juce::File machineIdFile("/etc/machine-id");
    if (machineIdFile.existsAsFile())
    {
        const juce::String id = machineIdFile.loadFileAsString().trim();
        if (id.isNotEmpty())
            return id.toStdString();
    }
#endif
    return juce::SystemStats::getUniqueDeviceID().toStdString();
}

juce::File getAppLicenseDir()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
        .getChildFile("DakMega")
        .getChildFile("cifrotronika");
}

bool isDebuggerOrInjectionActive()
{
#if JUCE_MAC
    if (std::getenv("DYLD_INSERT_LIBRARIES") != nullptr)
        return true;
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(::getpid()) };
    struct kinfo_proc info{};
    size_t size = sizeof(info);
    if (::sysctl(mib, 4, &info, &size, nullptr, 0) == 0)
    {
        if ((info.kp_proc.p_flag & P_TRACED) != 0)
            return true;
    }
#elif JUCE_WINDOWS
    if (::IsDebuggerPresent() != FALSE)
        return true;
#elif JUCE_LINUX
    if (std::getenv("LD_PRELOAD") != nullptr)
        return true;
#endif
    return false;
}

} // namespace

LicenseManager::LicenseManager()
{
    const std::string rawId = "cifrotronica-hwid-v1:" + getRawPlatformMachineId();
    crypto_blake2b(hwidHash_.data(), hwidHash_.size(),
                   reinterpret_cast<const uint8_t*>(rawId.data()), rawId.size());

    keysReady_ = loadOrCreateMachineKeypair() && loadOrCreateChallenge();
    reloadLicenses();
}

LicenseManager::~LicenseManager()
{
    crypto_wipe(skMachine_.data(), skMachine_.size());
    crypto_wipe(pendingChallenge_.data(), pendingChallenge_.size());
    for (auto& kv : profileKeys_)
        crypto_wipe(kv.second.data(), kv.second.size());
}

std::array<uint8_t, 32> LicenseManager::getMachineHwidHash() const
{
    return hwidHash_;
}

std::string LicenseManager::getMachineHwidPrefixHex() const
{
    return toHex(hwidHash_.data(), 8);
}

std::string LicenseManager::getMachineCode() const
{
    if (!keysReady_)
        return {};

    std::array<uint8_t, 48> payload{};
    std::memcpy(payload.data(), hwidHash_.data(), 8);
    std::memcpy(payload.data() + 8, pkMachine_.data(), 32);
    std::memcpy(payload.data() + 40, pendingChallenge_.data(), 8);
    return "CIFRO2-" + base64UrlEncode(payload.data(), payload.size());
}

bool LicenseManager::loadOrCreateMachineKeypair()
{
    const juce::File appDir = getAppLicenseDir();
    if (!appDir.exists())
        appDir.createDirectory();

    auto deriveSealKey = [&](std::array<uint8_t, 32>& outKey) {
        const std::string dom = "cifrotronica-key-v1:";
        crypto_blake2b_ctx ctx;
        crypto_blake2b_init(&ctx, outKey.size());
        crypto_blake2b_update(&ctx, reinterpret_cast<const uint8_t*>(dom.data()), dom.size());
        crypto_blake2b_update(&ctx, hwidHash_.data(), hwidHash_.size());
        crypto_blake2b_final(&ctx, outKey.data());
    };

    auto saveBoundKey = [&](const juce::File& keyFile) {
        std::array<uint8_t, 32> sealKey{};
        deriveSealKey(sealKey);
        uint8_t nonce[12]{};
        juce::Random::getSystemRandom().fillBitsRandomly(nonce, sizeof(nonce));
        uint8_t outBuf[12 + 32 + 16]{};
        std::memcpy(outBuf, nonce, 12);

        const std::string aad = "machine.key";
        crypto_aead_ctx ctx;
        crypto_aead_init_ietf(&ctx, sealKey.data(), nonce);
        crypto_aead_write(&ctx, outBuf + 12, outBuf + 12 + 32,
                          reinterpret_cast<const uint8_t*>(aad.data()), aad.size(),
                          skMachine_.data(), skMachine_.size());
        crypto_wipe(&ctx, sizeof(ctx));
        crypto_wipe(sealKey.data(), sealKey.size());

        keyFile.replaceWithData(outBuf, sizeof(outBuf));
#if !JUCE_WINDOWS
        ::chmod(keyFile.getFullPathName().toRawUTF8(), 0600);
#endif
    };

    const juce::File keyFile = appDir.getChildFile("machine.key");
    if (keyFile.existsAsFile())
    {
        juce::MemoryBlock mb;
        if (keyFile.loadFileAsData(mb))
        {
            if (mb.getSize() == 12 + 32 + 16)
            {
                std::array<uint8_t, 32> sealKey{};
                deriveSealKey(sealKey);
                const auto* ptr = static_cast<const uint8_t*>(mb.getData());
                const std::string aad = "machine.key";
                crypto_aead_ctx ctx;
                crypto_aead_init_ietf(&ctx, sealKey.data(), ptr);
                const int ok = crypto_aead_read(&ctx, skMachine_.data(), ptr + 12 + 32,
                                                reinterpret_cast<const uint8_t*>(aad.data()), aad.size(),
                                                ptr + 12, 32);
                crypto_wipe(&ctx, sizeof(ctx));
                crypto_wipe(sealKey.data(), sealKey.size());
                if (ok == 0)
                {
                    crypto_x25519_public_key(pkMachine_.data(), skMachine_.data());
                    return true;
                }
            }
            else if (mb.getSize() == 32)
            {
                // Migrate legacy unsealed machine.key to HWID-bound sealed format
                std::memcpy(skMachine_.data(), mb.getData(), 32);
                crypto_x25519_public_key(pkMachine_.data(), skMachine_.data());
                saveBoundKey(keyFile);
                return true;
            }
        }
    }

    juce::Random::getSystemRandom().fillBitsRandomly(skMachine_.data(), skMachine_.size());
    crypto_x25519_public_key(pkMachine_.data(), skMachine_.data());
    saveBoundKey(keyFile);
    return true;
}

bool LicenseManager::loadOrCreateChallenge()
{
    const juce::File chFile = getAppLicenseDir().getChildFile("challenge.bin");
    if (chFile.existsAsFile())
    {
        juce::MemoryBlock mb;
        if (chFile.loadFileAsData(mb) && mb.getSize() == 8)
        {
            std::memcpy(pendingChallenge_.data(), mb.getData(), 8);
            return true;
        }
    }
    juce::Random::getSystemRandom().fillBitsRandomly(pendingChallenge_.data(), pendingChallenge_.size());
    chFile.replaceWithData(pendingChallenge_.data(), pendingChallenge_.size());
#if !JUCE_WINDOWS
    ::chmod(chFile.getFullPathName().toRawUTF8(), 0600);
#endif
    return true;
}

bool LicenseManager::checkAndUpdateMonotonicClock(int64_t issuedUtc, std::string& outError)
{
    const int64_t nowUtc = static_cast<int64_t>(std::time(nullptr));
    constexpr int64_t kSkewToleranceSec = 300; // 5 minutes for NTP/timezone jitter

    if (issuedUtc > 0 && nowUtc + kSkewToleranceSec < issuedUtc)
    {
        outError = "System clock is earlier than license issue time.";
        return false;
    }

    std::array<uint8_t, 32> clockKey{};
    const std::string dom = "cifrotronica-clock-v1:";
    crypto_blake2b_ctx bctx;
    crypto_blake2b_init(&bctx, clockKey.size());
    crypto_blake2b_update(&bctx, reinterpret_cast<const uint8_t*>(dom.data()), dom.size());
    crypto_blake2b_update(&bctx, skMachine_.data(), skMachine_.size());
    crypto_blake2b_final(&bctx, clockKey.data());

    const juce::File sealFile = getAppLicenseDir().getChildFile("clock.seal");
    int64_t lastSeenUtc = 0;

    if (sealFile.existsAsFile())
    {
        juce::MemoryBlock mb;
        if (sealFile.loadFileAsData(mb) && mb.getSize() == 12 + 8 + 16)
        {
            const auto* ptr = static_cast<const uint8_t*>(mb.getData());
            uint8_t pt[8]{};
            const std::string aad = "clock.seal";
            crypto_aead_ctx ctx;
            crypto_aead_init_ietf(&ctx, clockKey.data(), ptr);
            const int ok = crypto_aead_read(&ctx, pt, ptr + 12 + 8,
                                            reinterpret_cast<const uint8_t*>(aad.data()), aad.size(),
                                            ptr + 12, 8);
            crypto_wipe(&ctx, sizeof(ctx));
            if (ok == 0)
            {
                std::memcpy(&lastSeenUtc, pt, sizeof(lastSeenUtc));
            }
            else
            {
                crypto_wipe(clockKey.data(), clockKey.size());
                outError = "Tampered clock seal detected.";
                return false;
            }
        }
    }

    if (lastSeenUtc > 0 && nowUtc + kSkewToleranceSec < lastSeenUtc)
    {
        crypto_wipe(clockKey.data(), clockKey.size());
        outError = "System clock rollback detected. Restore accurate time and renew license.";
        return false;
    }

    const int64_t newLastSeen = (std::max)(nowUtc, (std::max)(lastSeenUtc, issuedUtc));
    if (newLastSeen > lastSeenUtc || !sealFile.existsAsFile())
    {
        uint8_t nonce[12]{};
        juce::Random::getSystemRandom().fillBitsRandomly(nonce, sizeof(nonce));
        uint8_t pt[8]{};
        std::memcpy(pt, &newLastSeen, sizeof(newLastSeen));
        uint8_t outBuf[12 + 8 + 16]{};
        std::memcpy(outBuf, nonce, 12);

        const std::string aad = "clock.seal";
        crypto_aead_ctx ctx;
        crypto_aead_init_ietf(&ctx, clockKey.data(), nonce);
        crypto_aead_write(&ctx, outBuf + 12, outBuf + 12 + 8,
                          reinterpret_cast<const uint8_t*>(aad.data()), aad.size(),
                          pt, sizeof(pt));
        crypto_wipe(&ctx, sizeof(ctx));
        sealFile.replaceWithData(outBuf, sizeof(outBuf));
#if !JUCE_WINDOWS
        ::chmod(sealFile.getFullPathName().toRawUTF8(), 0600);
#endif
    }

    crypto_wipe(clockKey.data(), clockKey.size());
    return true;
}

void LicenseManager::reloadLicenses()
{
    for (auto& kv : profileKeys_)
        crypto_wipe(kv.second.data(), kv.second.size());
    profileKeys_.clear();
    loadedLicenses_.clear();

    if (!keysReady_ || isDebuggerOrInjectionActive())
        return;

    juce::Array<juce::File> searchDirs;
    searchDirs.add(getAppLicenseDir());
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("cifrotronika").getChildFile("TapeProfiles"));
    searchDirs.add(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory).getChildFile("cifrotronika").getChildFile("Presets"));

    for (const auto& dir : searchDirs)
    {
        if (!dir.isDirectory())
            continue;
        auto files = dir.findChildFiles(juce::File::findFiles, false, "*.cifrolic");
        for (const auto& f : files)
        {
            std::string err;
            tryLoadLicenseFile(f, err);
        }
        auto tpdbFiles = dir.findChildFiles(juce::File::findFiles, false, "*.tpdb");
        for (const auto& f : tpdbFiles)
        {
            std::string err;
            importEmbeddedLicenseFromTpdb(f, err);
        }
    }
}

bool LicenseManager::importLicenseFile(const juce::File& file, std::string& outError)
{
    if (!tryLoadLicenseFile(file, outError))
        return false;

    const juce::File appDir = getAppLicenseDir();
    if (!appDir.exists())
        appDir.createDirectory();
    const juce::File dest = appDir.getChildFile(file.getFileName());
    if (file != dest)
        file.copyFileTo(dest);

    return true;
}

bool LicenseManager::importEmbeddedLicenseFromTpdb(const juce::File& tpdbFile, std::string& outError)
{
    if (!tpdbFile.existsAsFile() || tpdbFile.getSize() < 16)
    {
        outError = "No embedded license in .tpdb.";
        return false;
    }

    juce::FileInputStream stream(tpdbFile);
    if (!stream.openedOk())
    {
        outError = "Failed to open .tpdb file.";
        return false;
    }

    const int64_t fileSize = stream.getTotalLength();
    if (fileSize < 16)
        return false;

    stream.setPosition(fileSize - 8);
    uint8_t footer[8] = {};
    if (stream.read(footer, 8) != 8 || std::memcmp(footer + 4, "CLIC", 4) != 0)
    {
        outError = "No embedded CLIC license footer.";
        return false;
    }

    const uint32_t licLen = readUint32LE(footer);
    if (licLen == 0 || licLen > 262144 || static_cast<int64_t>(licLen) + 8 >= fileSize)
    {
        outError = "Invalid embedded CLIC license length.";
        return false;
    }

    stream.setPosition(fileSize - 8 - static_cast<int64_t>(licLen));
    juce::MemoryBlock licBytes(licLen);
    if (stream.read(licBytes.getData(), static_cast<int>(licLen)) != static_cast<int>(licLen))
    {
        outError = "Failed to read embedded CLIC license.";
        return false;
    }

    return tryLoadLicenseFromMemory(licBytes, outError);
}

bool LicenseManager::tryLoadLicenseFile(const juce::File& file, std::string& outError)
{
    if (!file.existsAsFile())
    {
        outError = "License file does not exist.";
        return false;
    }

    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb))
    {
        outError = "Failed to read license file.";
        return false;
    }

    return tryLoadLicenseFromMemory(mb, outError);
}

bool LicenseManager::tryLoadLicenseFromMemory(const juce::MemoryBlock& licBytes, std::string& outError)
{
    if (!keysReady_)
    {
        outError = "Machine keypair is not initialized.";
        return false;
    }

    const juce::var root = juce::JSON::parse(
        juce::String::fromUTF8(static_cast<const char*>(licBytes.getData()), static_cast<int>(licBytes.getSize())));
    if (!root.isObject())
    {
        outError = "Invalid .cifrolic JSON format.";
        return false;
    }

    const int version = static_cast<int>(root.getProperty("version", 0));
    const juce::String payloadB64 = root.getProperty("payload_b64", "").toString();
    const juce::String sigB64 = root.getProperty("signature_b64", "").toString();

    if (version != 1 || payloadB64.isEmpty() || sigB64.isEmpty())
    {
        outError = "Unsupported license version or missing fields.";
        return false;
    }

    juce::MemoryBlock sigBytes;
    if (!base64UrlDecode(sigB64.toStdString(), sigBytes) || sigBytes.getSize() != 64)
    {
        outError = "Invalid license signature encoding.";
        return false;
    }

    const std::string payloadB64Utf8 = payloadB64.toStdString();
    if (crypto_ed25519_check(static_cast<const uint8_t*>(sigBytes.getData()),
                             kBotSignPublicKey.data(),
                             reinterpret_cast<const uint8_t*>(payloadB64Utf8.data()),
                             payloadB64Utf8.size()) != 0)
    {
        outError = "License signature verification failed.";
        return false;
    }

    juce::MemoryBlock payloadJsonBytes;
    if (!base64UrlDecode(payloadB64Utf8, payloadJsonBytes))
    {
        outError = "Failed to decode license payload.";
        return false;
    }

    const juce::var payload = juce::JSON::parse(
        juce::String::fromUTF8(static_cast<const char*>(payloadJsonBytes.getData()),
                               static_cast<int>(payloadJsonBytes.getSize())));
    if (!payload.isObject())
    {
        outError = "Invalid license payload JSON.";
        return false;
    }

    const std::string licHwid = payload.getProperty("hwid_prefix_hex", "").toString().toStdString();
    if (licHwid != getMachineHwidPrefixHex())
    {
        outError = "License is bound to a different machine.";
        return false;
    }

    const std::string licChallenge = payload.getProperty("challenge_hex", "").toString().toStdString();
    if (!licChallenge.empty() && licChallenge != toHex(pendingChallenge_.data(), pendingChallenge_.size()))
    {
        outError = "License challenge mismatch (first-launch verification required).";
        return false;
    }

    const int64_t issuedUtc = static_cast<int64_t>(static_cast<juce::int64>(payload.getProperty("issued_utc", 0)));
    if (!checkAndUpdateMonotonicClock(issuedUtc, outError))
        return false;

    const int64_t expiresUtc = static_cast<int64_t>(static_cast<juce::int64>(payload.getProperty("expires_utc", 0)));
    if (expiresUtc > 0 && static_cast<int64_t>(std::time(nullptr)) > expiresUtc)
    {
        outError = "License has expired.";
        return false;
    }

    juce::MemoryBlock epkBytes;
    if (!base64UrlDecode(payload.getProperty("ephemeral_pk_b64", "").toString().toStdString(), epkBytes) ||
        epkBytes.getSize() != 32)
    {
        outError = "Invalid ephemeral public key in license.";
        return false;
    }

    std::array<uint8_t, 32> sharedSecret{};
    crypto_x25519(sharedSecret.data(), skMachine_.data(), static_cast<const uint8_t*>(epkBytes.getData()));

    const std::string domain = "cifrotronica-wrap-v1:";
    crypto_blake2b_ctx bctx;
    std::array<uint8_t, 32> wrapKey{};
    crypto_blake2b_init(&bctx, wrapKey.size());
    crypto_blake2b_update(&bctx, reinterpret_cast<const uint8_t*>(domain.data()), domain.size());
    crypto_blake2b_update(&bctx, sharedSecret.data(), sharedSecret.size());
    crypto_blake2b_final(&bctx, wrapKey.data());
    crypto_wipe(sharedSecret.data(), sharedSecret.size());

    LoadedLicenseInfo licInfo;
    licInfo.licenseId = payload.getProperty("license_id", "").toString().toStdString();
    licInfo.expiresUtc = expiresUtc;

    const juce::var wrappedKeys = payload.getProperty("wrapped_keys", juce::var());
    if (auto* obj = wrappedKeys.getDynamicObject())
    {
        for (const auto& prop : obj->getProperties())
        {
            const std::string profileId = prop.name.toString().toStdString();
            const juce::var entry = prop.value;
            juce::MemoryBlock nonceMb, ctMb;
            if (!base64UrlDecode(entry.getProperty("nonce_b64", "").toString().toStdString(), nonceMb) ||
                nonceMb.getSize() != 12)
                continue;
            if (!base64UrlDecode(entry.getProperty("ct_b64", "").toString().toStdString(), ctMb) ||
                ctMb.getSize() != 48)
                continue;

            std::array<uint8_t, 32> profileKey{};
            const uint8_t* ctPtr = static_cast<const uint8_t*>(ctMb.getData());
            const uint8_t* macPtr = ctPtr + 32;

            crypto_aead_ctx aeadCtx;
            crypto_aead_init_ietf(&aeadCtx, wrapKey.data(), static_cast<const uint8_t*>(nonceMb.getData()));
            const int authRes = crypto_aead_read(&aeadCtx,
                                                 profileKey.data(),
                                                 macPtr,
                                                 reinterpret_cast<const uint8_t*>(profileId.data()),
                                                 profileId.size(),
                                                 ctPtr,
                                                 32);
            crypto_wipe(&aeadCtx, sizeof(aeadCtx));

            if (authRes == 0)
            {
                profileKeys_[profileId] = profileKey;
                licInfo.unlockedProfiles.push_back(profileId);
            }
            crypto_wipe(profileKey.data(), profileKey.size());
        }
    }

    crypto_wipe(wrapKey.data(), wrapKey.size());

    if (licInfo.unlockedProfiles.empty())
    {
        outError = "No profiles could be unwrapped for this machine.";
        return false;
    }

    loadedLicenses_.push_back(std::move(licInfo));
    return true;
}

bool LicenseManager::isProfileUnlocked(const std::string& profileId) const
{
    return profileKeys_.find(profileId) != profileKeys_.end();
}

std::optional<std::array<uint8_t, 32>> LicenseManager::getProfileKey(const std::string& profileId) const
{
    auto it = profileKeys_.find(profileId);
    if (it == profileKeys_.end())
        return std::nullopt;
    return it->second;
}

std::vector<LoadedLicenseInfo> LicenseManager::getLoadedLicenses() const
{
    return loadedLicenses_;
}

TpdbHeaderInfo LicenseManager::inspectTpdbHeader(const juce::File& tpdbFile)
{
    TpdbHeaderInfo info;
    if (!tpdbFile.existsAsFile() || tpdbFile.getSize() < 10)
        return info;

    juce::FileInputStream stream(tpdbFile);
    if (!stream.openedOk())
        return info;

    uint8_t prefixHead[10] = {};
    if (stream.read(prefixHead, 10) != 10)
        return info;

    if (std::memcmp(prefixHead, "TPDB", 4) != 0)
        return info;

    const uint16_t version = readUint16LE(prefixHead + 4);
    const uint32_t headerLen = readUint32LE(prefixHead + 6);
    if (version != 1 || headerLen == 0 || headerLen > 65536)
        return info;

    juce::MemoryBlock headerMb(headerLen);
    if (stream.read(headerMb.getData(), static_cast<int>(headerLen)) != static_cast<int>(headerLen))
        return info;

    const juce::var hdr = juce::JSON::parse(
        juce::String::fromUTF8(static_cast<const char*>(headerMb.getData()), static_cast<int>(headerLen)));
    if (!hdr.isObject())
        return info;

    info.profileId = hdr.getProperty("profile_id", "").toString().toStdString();
    info.displayName = hdr.getProperty("display_name", "").toString().toStdString();
    info.machineName = hdr.getProperty("machine_name", "").toString().toStdString();
    info.tapeFormulation = hdr.getProperty("tape_formulation", "").toString().toStdString();
    info.tapeSpeedIps = static_cast<double>(hdr.getProperty("tape_speed_ips", 15.0));
    info.eqStandard = hdr.getProperty("eq_standard", "NAB").toString().toStdString();
    info.isFree = static_cast<bool>(hdr.getProperty("free", false));
    info.valid = !info.profileId.empty();
    return info;
}

bool LicenseManager::extractFreeTpdbToZipMemory(const juce::File& tpdbFile,
                                               juce::MemoryBlock& outZipBytes,
                                               std::string& outError)
{
    juce::MemoryBlock rawFile;
    if (!tpdbFile.loadFileAsData(rawFile))
    {
        outError = "Failed to read .tpdb file.";
        return false;
    }

    const size_t totalSize = rawFile.getSize();
    if (totalSize < 14)
    {
        outError = "Corrupted or truncated .tpdb file.";
        return false;
    }

    const uint8_t* ptr = static_cast<const uint8_t*>(rawFile.getData());
    if (std::memcmp(ptr, "TPDB", 4) != 0 || readUint16LE(ptr + 4) != 1)
    {
        outError = "Invalid .tpdb header magic or version.";
        return false;
    }

    const uint32_t headerLen = readUint32LE(ptr + 6);
    const size_t prefixSize = 10 + static_cast<size_t>(headerLen);
    if (headerLen == 0 || prefixSize >= totalSize)
    {
        outError = "Invalid .tpdb header length.";
        return false;
    }

    const auto hdrStr = juce::String::fromUTF8(reinterpret_cast<const char*>(ptr + 10), static_cast<int>(headerLen));
    const auto hdr = juce::JSON::parse(hdrStr);
    if (!hdr.isObject() || !static_cast<bool>(hdr.getProperty("free", false)))
    {
        outError = "Profile is not a free/open .tpdb package.";
        return false;
    }

    const size_t zipLen = totalSize - prefixSize;
    outZipBytes.setSize(zipLen, false);
    std::memcpy(outZipBytes.getData(), ptr + prefixSize, zipLen);
    return true;
}

bool LicenseManager::decryptTpdbToZipMemory(const juce::File& tpdbFile,
                                            const std::array<uint8_t, 32>& profileKey,
                                            juce::MemoryBlock& outZipBytes,
                                            std::string& outError)
{
    juce::MemoryBlock rawFile;
    if (!tpdbFile.loadFileAsData(rawFile))
    {
        outError = "Failed to read .tpdb file.";
        return false;
    }

    if (isDebuggerOrInjectionActive())
    {
        outError = "Protected profiles are unavailable while a debugger or library injection is active.";
        return false;
    }

    size_t totalSize = rawFile.getSize();
    if (totalSize < 10 + 12 + 16)
    {
        outError = "Corrupted or truncated .tpdb file.";
        return false;
    }

    const uint8_t* ptr = static_cast<const uint8_t*>(rawFile.getData());
    if (totalSize >= 18 && std::memcmp(ptr + totalSize - 4, "CLIC", 4) == 0)
    {
        const uint32_t licLen = readUint32LE(ptr + totalSize - 8);
        if (licLen > 0 && static_cast<size_t>(licLen) + 8 < totalSize)
            totalSize -= (static_cast<size_t>(licLen) + 8);
    }
    if (std::memcmp(ptr, "TPDB", 4) != 0 || readUint16LE(ptr + 4) != 1)
    {
        outError = "Invalid .tpdb header magic or version.";
        return false;
    }

    const uint32_t headerLen = readUint32LE(ptr + 6);
    const size_t prefixSize = 10 + static_cast<size_t>(headerLen);
    if (headerLen == 0 || prefixSize + 12 + 16 > totalSize)
    {
        outError = "Invalid .tpdb header length.";
        return false;
    }

    const uint8_t* noncePtr = ptr + prefixSize;
    const uint8_t* ctPtr = noncePtr + 12;
    const size_t ctWithTagLen = totalSize - prefixSize - 12;
    const size_t ctLen = ctWithTagLen - 16;
    const uint8_t* macPtr = ctPtr + ctLen;

    outZipBytes.setSize(ctLen, false);
    crypto_aead_ctx ctx;
    crypto_aead_init_ietf(&ctx, profileKey.data(), noncePtr);
    const int res = crypto_aead_read(&ctx,
                                     static_cast<uint8_t*>(outZipBytes.getData()),
                                     macPtr,
                                     ptr,
                                     prefixSize,
                                     ctPtr,
                                     ctLen);
    crypto_wipe(&ctx, sizeof(ctx));

    if (res != 0)
    {
        outZipBytes.reset();
        outError = "Decryption failed (wrong key or tampered .tpdb file).";
        return false;
    }

    return true;
}

bool isDebuggerOrInjectionActive()
{
#if JUCE_MAC
    if (std::getenv("DYLD_INSERT_LIBRARIES") != nullptr)
        return true;
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(::getpid()) };
    struct kinfo_proc info{};
    size_t size = sizeof(info);
    if (::sysctl(mib, 4, &info, &size, nullptr, 0) == 0)
    {
        if ((info.kp_proc.p_flag & P_TRACED) != 0)
            return true;
    }
#elif JUCE_WINDOWS
    if (::IsDebuggerPresent() != FALSE)
        return true;
#elif JUCE_LINUX
    if (std::getenv("LD_PRELOAD") != nullptr)
        return true;
#endif
    return false;
}

} // namespace tapedb
