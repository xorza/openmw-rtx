#pragma once

#include <smmintrin.h>

/// SSE4.1's loads and stores by a plain pointer, whose casts would else stand at every use.
namespace Rtx::Vectors {
inline __m128i loadInts(const void* sixteenBytes) {
    return _mm_loadu_si128(static_cast<const __m128i*>(sixteenBytes));
}

inline void storeInts(void* sixteenBytes, const __m128i value) {
    _mm_storeu_si128(static_cast<__m128i*>(sixteenBytes), value);
}
} // namespace Rtx::Vectors
