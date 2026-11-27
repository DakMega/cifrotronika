#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <complex>
#include <cstddef>
#include <memory>
#include <vector>

namespace tapedb
{

class VolterraEngine
{
public:
    static constexpr int kMaxChannels = 2;

    VolterraEngine() = default;
    ~VolterraEngine() = default;
    VolterraEngine(const VolterraEngine&) = delete;
    VolterraEngine& operator=(const VolterraEngine&) = delete;
    VolterraEngine(VolterraEngine&&) noexcept = delete;
    VolterraEngine& operator=(VolterraEngine&&) noexcept = delete;

    void prepare(double sampleRate, int maxBlockSize = 512);
    void reset() noexcept;
    void loadFromPackage(const TapeDbPackage& package);
    void configure(const VolterraSpec& spec);
    void setMasterMode(bool master) noexcept { masterMode_ = master; }
    [[nodiscard]] bool isMasterMode() const noexcept { return masterMode_; }

    void process(float* left, float* right, int numSamples) noexcept;
    void process(float* const* channelData, int numChannels, int numSamples) noexcept;

    [[nodiscard]] bool isConfigured() const noexcept { return configured_; }
    [[nodiscard]] int getLatencySamples() const noexcept { return latencySamples_; }
    [[nodiscard]] int getOversamplingFactor() const noexcept { return static_cast<int>(oversampling_.getOversamplingFactor()); }
    [[nodiscard]] float getMinLevelVu() const noexcept { return minLevelVu_; }
    [[nodiscard]] float getMaxLevelVu() const noexcept { return maxLevelVu_; }

private:
    void configureChannel(int channel, const std::vector<float>& h2, const std::vector<float>& h3,
                          double sourceSampleRate, double targetSampleRate);
    void processChannel(int channel, float* samples, int numSamples) noexcept;

    juce::dsp::Oversampling<float> oversampling_{2u};
    std::unique_ptr<juce::dsp::FFT> forwardFft_;
    std::unique_ptr<juce::dsp::FFT> inverseFft_;
    std::array<std::vector<float>, kMaxChannels> overlap_;
    std::array<std::vector<std::complex<float>>, kMaxChannels> spectrum2_;
    std::array<std::vector<std::complex<float>>, kMaxChannels> spectrum3_;
    std::vector<std::complex<float>> fftWork_;
    std::vector<float> blockTail_;
    std::vector<float> monoScratch_;

    double sampleRate_{96000.0};
    int maxBlockSize_{512};
    int hopSamples_{256};
    int fftSize_{0};
    int latencySamples_{0};
    float minLevelVu_{-24.0f};
    float maxLevelVu_{12.0f};
    bool configured_{false};
    bool masterMode_{false};
};

} // namespace tapedb
