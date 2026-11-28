// Flush denormal (tiny) floats to zero while the engine renders. Reverb and filter tails that
// fade towards silence otherwise produce denormals, which some CPUs process up to 100x more
// slowly: a classic cause of clicks at small buffer sizes. Restores the previous mode after.
#pragma once

#if defined(__SSE__) || defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__)
#include <xmmintrin.h>
#define YNOT_FTZ_SSE 1
#elif defined(__aarch64__) && !defined(_MSC_VER)
#define YNOT_FTZ_ARM 1
#endif

namespace ynot::detail {

class ScopedFlushDenormals {
public:
    ScopedFlushDenormals() {
#if YNOT_FTZ_SSE
        saved_ = _mm_getcsr();
        _mm_setcsr(saved_ | 0x8040u);  // flush-to-zero + denormals-are-zero
#elif YNOT_FTZ_ARM
        __asm__ __volatile__("mrs %0, fpcr" : "=r"(saved_));
        const unsigned long long ftz = saved_ | (1ull << 24);
        __asm__ __volatile__("msr fpcr, %0" : : "r"(ftz));
#endif
    }
    ~ScopedFlushDenormals() {
#if YNOT_FTZ_SSE
        _mm_setcsr(saved_);
#elif YNOT_FTZ_ARM
        __asm__ __volatile__("msr fpcr, %0" : : "r"(saved_));
#endif
    }
    ScopedFlushDenormals(const ScopedFlushDenormals&) = delete;
    ScopedFlushDenormals& operator=(const ScopedFlushDenormals&) = delete;

private:
#if YNOT_FTZ_SSE
    unsigned int saved_ = 0;
#else
    unsigned long long saved_ = 0;
#endif
};

}  // namespace ynot::detail
