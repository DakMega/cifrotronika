#pragma once

#include <tapedb/TapeDbPackage.hpp>

#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <complex>
#include <cstddef>
#include <vector>

namespace tapedb
{

/**
 * @brief Level-dependent complex FIR driven by measured phase_response sidecars.
 *
 * The stitched magnitude is combined with the measured phase bin-by-bin.
 * Unreliable phase bins are linearly interpolated in the complex domain, with
 * nearest-bin holds at the edges. A minimum-phase response is used only when a
 * level has no valid phase bins. Circularly aligned pre-roll, including bulk
 * delay guards, is unwrapped and linearly shifted with zero padding to one
 * common per-channel reference-peak anchor before their complex spectra are
 * interpolated, so circular wrap cannot become late IR energy. Runtime
 * convolution starts at the first active tap rather than the reference peak,
 * preserving noncausal pre-ring while keeping peak latency unchanged.
 *
 * Convolution uses fixed 256-sample overlap-add frames. This gives deterministic
 * block-size invariance and a fixed 256-sample algorithmic latency in addition
 * to the explicit common FIR reference anchor. All buffers are allocated in
 * prepare/load; process() is allocation-free.
 */
class PhaseResponseFir
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kConvolutionBlockSize = 256;
    static constexpr int kPartitionSize = kConvolutionBlockSize / 2;

    PhaseResponseFir();
    ~PhaseResponseFir() = default;

    PhaseResponseFir(const PhaseResponseFir&) = delete;
    PhaseResponseFir& operator=(const PhaseResponseFir&) = delete;
    PhaseResponseFir(PhaseResponseFir&&) noexcept = delete;
    PhaseResponseFir& operator=(PhaseResponseFir&&) noexcept = delete;

    void prepare(double sampleRate, int maxBlockSize = 512, int numChannels = 2);
    void reset() noexcept;
    void loadFromPackage(const TapeDbPackage& package);

    void setMasterMode(bool master) noexcept { masterMode_ = master; }
    void setFlattestChannelMode(bool flattest) noexcept { flattestChannel_ = flattest; }

    void process(float* const* channelData, int numChannels, int numSamples) noexcept;

    [[nodiscard]] bool isLoaded() const noexcept { return loaded_; }
    [[nodiscard]] int getLatencySamples() const noexcept;
    [[nodiscard]] int getChannelLatencySamples(int channel) const noexcept;
    [[nodiscard]] int getTailLengthSamples() const noexcept { return std::max(0, filterLength_ - 1); }
    [[nodiscard]] float getCurrentLevelVu(int channel = 0) const noexcept;
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }

    /** Complex response of the aligned, level-interpolated FIR (analysis/tests). */
    [[nodiscard]] std::complex<double> evaluateTransferFunction(double frequencyHz, float levelVu,
                                                                int channel = 0) const;

    /** Aligned coefficients for one measured level (analysis/tests). */
    [[nodiscard]] std::vector<float> getAlignedTaps(int levelIndex, int channel = 0) const;

private:
    struct ChannelState
    {
        std::vector<float> input;
        std::vector<float> output;
        std::vector<float> overlap;
        std::vector<std::complex<float>> work;
        std::vector<std::complex<float>> inputSpectrum;
        std::vector<std::complex<float>> spectrum;
        std::vector<float> accumulated;
        std::vector<float> anchorDelay;
        size_t anchorWritePosition{0};
        size_t anchorMask{0};
        int inputPosition{0};
        int outputPosition{0};
        int outputCount{0};
        int lowerLevel{0};
        int upperLevel{0};
        float levelVu{-120.0f};
        float envelope{0.0f};
        float interpolationWeight{0.0f};
    };

    void processFrame(int channel) noexcept;
    void updateLevelWeights(int channel) noexcept;
    void interpolateSpectrum(int channel) noexcept;
    [[nodiscard]] int sourceChannel(int channel) const noexcept;

    juce::dsp::FFT fft_{9}; // 2^9 = 512-point complex FFT (256-sample frames, 128-tap partitions)
    std::array<ChannelState, kMaxChannels> states_;
    std::array<std::vector<std::vector<float>>, kMaxChannels> alignedTaps_;
    std::array<std::vector<std::vector<std::complex<float>>>, kMaxChannels> spectra_;
    std::array<int, kMaxChannels> anchors_{{0, 0}};
    std::array<int, kMaxChannels> runtimeAnchors_{{0, 0}};
    std::array<int, kMaxChannels> convolutionLengths_{{1, 1}};

    std::vector<float> levels_;
    double sampleRate_{48000.0};
    int maxBlockSize_{512};
    int numChannels_{2};
    int filterLength_{0};
    int convolutionLength_{0};
    int numPartitions_{0};
    float nominal0vuRmsDbfs_{-13.3f};
    float envelopeAlpha_{0.999f};
    float weightAlpha_{0.99f};
    bool loaded_{false};
    bool masterMode_{false};
    bool flattestChannel_{false};
};

} // namespace tapedb
