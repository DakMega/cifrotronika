#pragma once

#include <array>
#include <vector>
#include <cstddef>
#include <cmath>
#include <cstdint>
#include <algorithm>

namespace tapedb
{

// Forward declaration of TapeDbPackage to avoid circular dependency
class TapeDbPackage;

/**
 * @brief 128-tap minimum-phase FIR filter modeling magnetic tape slit/gap losses.
 * 
 * Implements direct time-domain circular convolution with strictly zero algorithmic
 * latency (0 samples delay). Features a 256-sample circular history buffer with
 * branchless power-of-two bitwise wrapping (& 255).
 * 
 * Automatically adapts native 96 kHz impulse responses (ir_wallace_linear.wav) to
 * arbitrary host sample rates (44.1 kHz to 192 kHz) via Lanczos-6 windowed sinc
 * interpolation with anti-aliasing cutoff and DC gain conservation.
 */
class WallaceLinearFilter
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kBufferLength = 256;
    static constexpr int kBufferMask = 255;
    static constexpr int kNativeTaps = 128;
    static constexpr double kNativeSampleRate = 96000.0;

    WallaceLinearFilter();
    ~WallaceLinearFilter() = default;

    // Disallow copying to prevent accidental state duplication
    WallaceLinearFilter(const WallaceLinearFilter&) = delete;
    WallaceLinearFilter& operator=(const WallaceLinearFilter&) = delete;

    // Allow moving
    WallaceLinearFilter(WallaceLinearFilter&&) noexcept = default;
    WallaceLinearFilter& operator=(WallaceLinearFilter&&) noexcept = default;

    /**
     * @brief Prepares filter for host sample rate and block size.
     * @param sampleRate Host audio sample rate in Hz (e.g., 44100, 48000, 96000, 192000).
     * @param maxBlockSize Maximum processing block size in samples.
     * @param numChannels Number of audio channels (clamped to [1, kMaxChannels]).
     */
    void prepare(double sampleRate, int maxBlockSize = 512, int numChannels = 2);

    /**
     * @brief Clears circular history buffers and resets write pointers to zero.
     */
    void reset() noexcept;

    /**
     * @brief Loads native FIR taps (typically 128 taps at 96 kHz) and recalculates host taps.
     * @param wallaceFirTaps Raw impulse response taps from ir_wallace_linear.wav.
     * @param nativeSampleRate Native sample rate of the provided taps (default 96000.0 Hz).
     */
    void loadTaps(const std::vector<float>& wallaceFirTaps, double nativeSampleRate = 96000.0);
    void loadStereoTaps(const std::vector<float>& left, const std::vector<float>& right,
                        double nativeSampleRate = 96000.0);

    /**
     * @brief Loads Wallace FIR taps directly from a parsed TapeDbPackage.
     * @param package Reference to loaded package bundle.
     */
    void loadFromPackage(const TapeDbPackage& package);
    void setMasterMode(bool master) noexcept { masterMode_ = master; }
    [[nodiscard]] bool isMasterMode() const noexcept { return masterMode_; }

    /**
     * @brief Real-time multi-channel block processing. Zero allocations, lock-free.
     * @param channelData Planar array of channel float pointers [numChannels][numSamples].
     * @param numChannels Number of channels to process.
     * @param numSamples Number of samples per channel.
     */
    void process(float* const* channelData, int numChannels, int numSamples) noexcept;

    /**
     * @brief In-place single-channel block processing.
     * @param channelData Pointer to sample buffer.
     * @param numSamples Number of samples.
     * @param channelIndex Channel index (0 for Left, 1 for Right).
     */
    void process(float* channelData, int numSamples, int channelIndex = 0) noexcept;

    /**
     * @brief Processes a single sample on a specified channel.
     * @param channel Channel index (0 or 1).
     * @param sample Input audio sample.
     * @return Filtered output sample.
     */
    [[nodiscard]] inline float processSample(int channel, float sample) noexcept
    {
        const int ch = (channel >= 0 && channel < numChannels_) ? channel : 0;
        int wp = writePos_[ch];
        history_[ch][wp] = sample;

        float s0 = 0.0f, s1 = 0.0f, s2 = 0.0f, s3 = 0.0f;
        const int N = numTapsAligned_;
        const float* const h = history_[ch].data();
        const float* const t = (masterMode_ || ch == 0 ? taps_ : tapsR_).data();

#if defined(__clang__)
        #pragma clang loop unroll_count(4)
#endif
        for (int k = 0; k < N; k += 4)
        {
            s0 += t[k + 0] * h[(wp - (k + 0)) & kBufferMask];
            s1 += t[k + 1] * h[(wp - (k + 1)) & kBufferMask];
            s2 += t[k + 2] * h[(wp - (k + 2)) & kBufferMask];
            s3 += t[k + 3] * h[(wp - (k + 3)) & kBufferMask];
        }

        writePos_[ch] = (wp + 1) & kBufferMask;
        return (s0 + s1) + (s2 + s3);
    }

    // State Inspection & Diagnostics
    [[nodiscard]] int getNumTaps() const noexcept { return numTaps_; }
    [[nodiscard]] int getNumTapsAligned() const noexcept { return numTapsAligned_; }
    [[nodiscard]] const float* getTaps(int channel = 0) const noexcept { return (channel == 1 ? tapsR_ : taps_).data(); }
    [[nodiscard]] std::vector<float> getTapsVector(int channel = 0) const;
    [[nodiscard]] double getSampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] static constexpr int getLatencySamples() noexcept { return 0; }
    [[nodiscard]] bool isPrepared() const noexcept { return prepared_; }

private:
    static double sinc(double x) noexcept;
    void recalculateTaps();

    double sampleRate_{96000.0};
    double nativeSampleRate_{96000.0};
    int numChannels_{2};
    int numTaps_{128};
    int numTapsAligned_{128};
    bool prepared_{false};
    bool buildingRightChannel_{false};
    bool masterMode_{false};

    std::vector<float> nativeTaps_;
    std::vector<float> nativeTapsR_;
    alignas(16) std::array<float, kBufferLength> taps_{};
    alignas(16) std::array<float, kBufferLength> tapsR_{};
    alignas(16) std::array<float, kBufferLength> history_[kMaxChannels]{};
    int writePos_[kMaxChannels]{};
};

} // namespace tapedb
