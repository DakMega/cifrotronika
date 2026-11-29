#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <tapedb/TapeEngine.hpp>
#include <tapedb/TapeDbPackage.hpp>
#include <tapedb/LicenseManager.hpp>
#include <atomic>
#include <memory>
#include <vector>

class TapeDbAudioProcessor : public juce::AudioProcessor,
                             public juce::AudioProcessorValueTreeState::Listener,
                             private juce::AsyncUpdater {
public:
    TapeDbAudioProcessor();
    ~TapeDbAudioProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    void parameterChanged(const juce::String& parameterID, float newValue) override;

    // APVTS and Parameters
    juce::AudioProcessorValueTreeState& getAPVTS() noexcept { return apvts_; }

    // Preset loading and discovery
    bool loadPresetFromDirectory(const juce::File& dir);
    juce::Array<juce::File> getDiscoveredPresets() const;
    juce::String getCurrentPresetPath() const;
    juce::String getCurrentPresetName() const;
    juce::String getMachineProfileSummary() const;
    juce::String getTapeDetailsSummary() const;

    // Loaded-package metadata and real host transport state for the editor.
    float getTapeSpeedCmS() const noexcept { return 2.54f * getTapeSpeedIps(); }
    float getTapeSpeedIps() const noexcept { return tapeSpeedIps_.load(std::memory_order_relaxed); }
    juce::String getEqStandard() const;
    bool isHostPlaying() const noexcept { return hostPlaying_.load(std::memory_order_relaxed); }
    bool isHostRecording() const noexcept { return hostRecording_.load(std::memory_order_relaxed); }

    // Telemetry meter values for GUI
    float getInPeakL() const noexcept { return meterInPeakL_.load(std::memory_order_relaxed); }
    float getInPeakR() const noexcept { return meterInPeakR_.load(std::memory_order_relaxed); }
    float consumeLatchedInPeakL() noexcept
    {
        return std::max(meterInPeakL_.load(std::memory_order_relaxed),
                        pendingInPeakMaxL_.exchange(-100.0f, std::memory_order_acq_rel));
    }
    float consumeLatchedInPeakR() noexcept
    {
        return std::max(meterInPeakR_.load(std::memory_order_relaxed),
                        pendingInPeakMaxR_.exchange(-100.0f, std::memory_order_acq_rel));
    }
    float consumeLatchedOutPeakL() noexcept
    {
        return std::max(meterOutPeakL_.load(std::memory_order_relaxed),
                        pendingOutPeakMaxL_.exchange(-100.0f, std::memory_order_acq_rel));
    }
    float consumeLatchedOutPeakR() noexcept
    {
        return std::max(meterOutPeakR_.load(std::memory_order_relaxed),
                        pendingOutPeakMaxR_.exchange(-100.0f, std::memory_order_acq_rel));
    }
    float getOutPeakL() const noexcept { return meterOutPeakL_.load(std::memory_order_relaxed); }
    float getOutPeakR() const noexcept { return meterOutPeakR_.load(std::memory_order_relaxed); }
    float getInRmsL() const noexcept { return meterInRmsL_.load(std::memory_order_relaxed); }
    float getInRmsR() const noexcept { return meterInRmsR_.load(std::memory_order_relaxed); }
    float getOutRmsL() const noexcept { return meterOutRmsL_.load(std::memory_order_relaxed); }
    float getOutRmsR() const noexcept { return meterOutRmsR_.load(std::memory_order_relaxed); }
    float getInVuLevelL() const noexcept { return meterInVuL_.load(std::memory_order_relaxed); }
    float getInVuLevelR() const noexcept { return meterInVuR_.load(std::memory_order_relaxed); }
    float getInVuPeak() const noexcept { return meterInVuPeak_.load(std::memory_order_relaxed); }
    float getOutVuLevelL() const noexcept { return meterOutVuL_.load(std::memory_order_relaxed); }
    float getOutVuLevelR() const noexcept { return meterOutVuR_.load(std::memory_order_relaxed); }
    float getVuLevelL() const noexcept { return meterOutVuL_.load(std::memory_order_relaxed); }
    float getVuLevelR() const noexcept { return meterOutVuR_.load(std::memory_order_relaxed); }
    float getNominal0vuRmsDbfs() const noexcept { return nominal0vuRmsDbfs_.load(std::memory_order_relaxed); }
    float getThdPercent() const noexcept { return meterThdPercent_.load(std::memory_order_relaxed); }
    bool isPresetLoaded() const noexcept { return presetLoadedFlag_.load(std::memory_order_relaxed); }

    tapedb::LicenseManager& getLicenseManager() noexcept { return licenseManager_; }
    const tapedb::LicenseManager& getLicenseManager() const noexcept { return licenseManager_; }
    juce::String getMachineCode() const { return juce::String(licenseManager_.getMachineCode()); }
    juce::String getLastLicenseError() const { return lastLicenseError_; }
    bool importLicenseFile(const juce::File& file, juce::String& outError);
    static juce::File getTapeProfilesDirectory();

    // Parameter IDs
    static constexpr const char* kParamInputGain = "inputGain";
    static constexpr const char* kParamOutputGain = "outputGain";
    static constexpr const char* kParamBypass = "bypass";
    static constexpr const char* kParamDryWet = "dryWet";
    static constexpr const char* kParamNoiseEnabled = "noiseEnabled";
    static constexpr const char* kParamNoiseLevel = "noiseLevel";
    static constexpr const char* kParamWowFlutterEnabled = "wowFlutterEnabled";
    static constexpr const char* kParamWowFlutterDepth = "wowFlutterDepth";
    static constexpr const char* kParamTransportSync = "transportSync";
    static constexpr const char* kParamGainMatch = "gainMatch";
    static constexpr const char* kParamFixedLatency = "fixedLatency";
    static constexpr const char* kParamPhaseDispersion = "phaseDispersion";
    static constexpr const char* kParamSlewRateLimiter = "slewRateLimiter";
    static constexpr const char* kParamAzimuthEnabled = "azimuthEnabled";
    static constexpr const char* kParamSimulationProfile = "simulationProfile";
    static constexpr const char* kParamPreciseSimulation = "preciseSimulation";
    static constexpr const char* kParamFlattestLinear = "flattestLinear";

    void setUserAdjustingInputGain(bool adjusting) noexcept;
    void setUserAdjustingOutputGain(bool adjusting) noexcept
    {
        userAdjustingOutputGain_.store(adjusting, std::memory_order_relaxed);
        if (adjusting)
            hasProgrammaticOutputWindow_.store(false, std::memory_order_relaxed);
    }

private:
    struct ProcessingMode
    {
        int simulationProfile{3};
        bool bypass{false};
        bool noiseEnabled{true};
        bool wowFlutterEnabled{true};
        bool transportSync{true};
        bool fixedLatency{true};
        bool phaseDispersion{true};
        bool slewRateLimiter{true};
        bool azimuthEnabled{true};
        bool preciseSimulation{true};
        bool flattestLinear{false};
        bool masterMode{false};
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    static ProcessingMode getProfileDefaults(int profileIndex) noexcept;
    ProcessingMode resolveProcessingMode() const noexcept;
    void applyProfileParameters(int profileIndex);
    void setGainMatchActive(bool enabled) noexcept;
    void compensateGainMatch(const juce::String& changedParameterID, float newValue) noexcept;
    void handleAsyncUpdate() override;
    void applyProcessingModeLocked();

    juce::AudioProcessorValueTreeState apvts_;
    std::atomic<float>* inputGainParam_{nullptr};
    std::atomic<float>* outputGainParam_{nullptr};
    std::atomic<float>* bypassParam_{nullptr};
    std::atomic<float>* dryWetParam_{nullptr};
    std::atomic<float>* noiseEnabledParam_{nullptr};
    std::atomic<float>* noiseLevelParam_{nullptr};
    std::atomic<float>* wowFlutterEnabledParam_{nullptr};
    std::atomic<float>* wowFlutterDepthParam_{nullptr};
    std::atomic<float>* transportSyncParam_{nullptr};
    std::atomic<float>* gainMatchParam_{nullptr};
    std::atomic<float>* fixedLatencyParam_{nullptr};
    std::atomic<float>* phaseDispersionParam_{nullptr};
    std::atomic<float>* slewRateLimiterParam_{nullptr};
    std::atomic<float>* azimuthEnabledParam_{nullptr};
    std::atomic<float>* simulationProfileParam_{nullptr};
    std::atomic<float>* preciseSimulationParam_{nullptr};
    std::atomic<float>* flattestLinearParam_{nullptr};
    int lastReportedLatency_{-1};

    bool updatingProfileParameters_{false};
    bool updatingGainMatchParameters_{false};
    bool restoringState_{false};
    std::atomic<bool> gainMatchActive_{false};
    std::atomic<float> gainMatchBaselineDb_{0.0f};
    std::atomic<bool> userAdjustingInputGain_{false};
    std::atomic<bool> userAdjustingOutputGain_{false};
    std::atomic<bool> outputGestureActiveFromInput_{false};
    std::atomic<bool> hasProgrammaticOutputWindow_{false};
    std::atomic<double> lastProgrammaticOutputTimeMs_{0.0};
    std::atomic<float> programmaticOutputMinDb_{0.0f};
    std::atomic<float> programmaticOutputMaxDb_{0.0f};
    std::atomic<bool> pendingGainMatchNotifyInput_{false};
    std::atomic<bool> pendingGainMatchNotifyOutput_{false};
    std::atomic<float> tapeSpeedIps_{0.0f};
    std::atomic<bool> hostPlaying_{false};
    std::atomic<bool> hostRecording_{false};

    tapedb::LicenseManager licenseManager_;
    juce::String lastLicenseError_;
    tapedb::TapeEngine engine_;
    std::unique_ptr<tapedb::TapeDbPackage> currentPackage_;
    juce::String currentPresetPath_;
    juce::String currentPresetName_{"None"};
    juce::String machineProfileSummary_{"No TapeDB loaded"};
    juce::String tapeDetailsSummary_{"Select or load a preset"};

    double currentSampleRate_{48000.0};
    int currentBlockSize_{512};
    double freeRunningTimeSeconds_{0.0};
    std::atomic<bool> presetLoadedFlag_{false};

    // Telemetry atomics
    std::atomic<float> meterInPeakL_{-100.0f};
    std::atomic<float> meterInPeakR_{-100.0f};
    std::atomic<float> pendingInPeakMaxL_{-100.0f};
    std::atomic<float> pendingInPeakMaxR_{-100.0f};
    std::atomic<float> meterOutPeakL_{-100.0f};
    std::atomic<float> meterOutPeakR_{-100.0f};
    std::atomic<float> pendingOutPeakMaxL_{-100.0f};
    std::atomic<float> pendingOutPeakMaxR_{-100.0f};
    std::atomic<float> meterInRmsL_{-100.0f};
    std::atomic<float> meterInRmsR_{-100.0f};
    std::atomic<float> meterOutRmsL_{-100.0f};
    std::atomic<float> meterOutRmsR_{-100.0f};
    std::atomic<float> meterInVuL_{-30.0f};
    std::atomic<float> meterInVuR_{-30.0f};
    std::atomic<float> meterInVuPeak_{-100.0f};
    std::atomic<float> meterOutVuL_{-30.0f};
    std::atomic<float> meterOutVuR_{-30.0f};
    std::atomic<float> nominal0vuRmsDbfs_{-13.3f};
    std::atomic<float> meterThdPercent_{0.0f};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TapeDbAudioProcessor)
};
