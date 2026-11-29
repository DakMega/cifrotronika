#pragma once

#include <cstdint>
#include <cmath>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <xmmintrin.h>
#include <pmmintrin.h>
#elif defined(_MSC_VER) && defined(_M_ARM64)
#include <intrin.h>
#endif

namespace tapedb
{

/**
 * @brief Software denormal flush utility matching clean-room constant 1.0e-30f.
 */
template <typename T>
[[nodiscard]] inline T flushDenormal(T val) noexcept
{
    return (std::abs(val) < static_cast<T>(1.0e-30)) ? static_cast<T>(0) : val;
}

/**
 * @brief In-place buffer denormal flusher.
 */
inline void flushBufferDenormals(float* buffer, int count) noexcept
{
    if (buffer == nullptr || count <= 0)
    {
        return;
    }
    for (int i = 0; i < count; ++i)
    {
        buffer[i] = flushDenormal(buffer[i]);
    }
}

/**
 * @brief RAII Scoped Guard to configure CPU hardware Flush-To-Zero (FTZ)
 * and Denormals-Are-Zero (DAZ) flags on supported architectures (x86_64 and ARM64).
 */
class ScopedNoDenormals
{
public:
    ScopedNoDenormals() noexcept
    {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        savedCsr_ = _mm_getcsr();
        // Bit 15: FTZ (Flush-to-Zero), Bit 6: DAZ (Denormals-Are-Zero)
        _mm_setcsr(savedCsr_ | 0x8040);
#elif defined(_MSC_VER) && defined(_M_ARM64)
        savedFpcr_ = static_cast<uint64_t>(_ReadStatusReg(ARM64_FPCR));
        // Bit 24 of FPCR is Flush-to-Zero (FZ)
        _WriteStatusReg(ARM64_FPCR, savedFpcr_ | (1ULL << 24));
#elif defined(__aarch64__)
        uint64_t fpcr = 0;
        asm volatile("mrs %0, fpcr" : "=r"(fpcr));
        savedFpcr_ = fpcr;
        // Bit 24 of FPCR is Flush-to-Zero (FZ)
        fpcr |= (1ULL << 24);
        asm volatile("msr fpcr, %0" : : "r"(fpcr));
#endif
    }

    ~ScopedNoDenormals() noexcept
    {
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
        _mm_setcsr(savedCsr_);
#elif defined(_MSC_VER) && defined(_M_ARM64)
        _WriteStatusReg(ARM64_FPCR, savedFpcr_);
#elif defined(__aarch64__)
        asm volatile("msr fpcr, %0" : : "r"(savedFpcr_));
#endif
    }

    ScopedNoDenormals(const ScopedNoDenormals&) = delete;
    ScopedNoDenormals& operator=(const ScopedNoDenormals&) = delete;
    ScopedNoDenormals(ScopedNoDenormals&&) = delete;
    ScopedNoDenormals& operator=(ScopedNoDenormals&&) = delete;

private:
#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
    uint32_t savedCsr_{0};
#elif defined(__aarch64__) || defined(_M_ARM64)
    uint64_t savedFpcr_{0};
#else
    uint32_t dummy_{0};
#endif
};

} // namespace tapedb
