// File: bc7enc.c - Richard Geldreich, Jr. 3/31/2020 - MIT license or public domain (see end of file)
// Currently supports modes 1, 6 for RGB blocks, and modes 5, 6, 7 for RGBA blocks.
#include <algorithm>
#include <cstdint>
#include <mutex>
#include <span>

#include <assert.h>
#include <limits.h>
#include <math.h>
#include <nmmintrin.h>
#include <string.h>

#include "bc7.hpp"

struct color_rgba {
    std::uint8_t m_c[4];
};

// Helpers
static inline std::int32_t clampi(std::int32_t value, std::int32_t low, std::int32_t high) {
    if (value < low) {
        value = low;
    } else if (value > high) {
        value = high;
    }
    return value;
}

static inline float clampf(float value, float low, float high) {
    if (value < low) {
        value = low;
    } else if (value > high) {
        value = high;
    }
    return value;
}

static inline float saturate(float value) {
    return clampf(value, 0, 1.0f);
}

static inline std::int32_t minimumi(std::int32_t a, std::int32_t b) {
    return (a < b) ? a : b;
}

static inline std::uint32_t minimumu(std::uint32_t a, std::uint32_t b) {
    return (a < b) ? a : b;
}

static inline std::uint32_t maximumu(std::uint32_t a, std::uint32_t b) {
    return (a > b) ? a : b;
}

static inline float maximumf(float a, float b) {
    return (a > b) ? a : b;
}

static inline std::int32_t squarei(std::int32_t i) {
    return i * i;
}

static inline float squaref(float i) {
    return i * i;
}

static inline void swapu(std::uint32_t* a, std::uint32_t* b) {
    std::uint32_t t = *a;
    *a = *b;
    *b = t;
}

struct vec4F {
    float m_c[4];
};

static inline color_rgba* color_quad_u8_set(
    color_rgba* pRes,
    std::int32_t r,
    std::int32_t g,
    std::int32_t b,
    std::int32_t a
) {
    assert((std::uint32_t)(r | g | b | a) <= 255);
    pRes->m_c[0] = (std::uint8_t)r;
    pRes->m_c[1] = (std::uint8_t)g;
    pRes->m_c[2] = (std::uint8_t)b;
    pRes->m_c[3] = (std::uint8_t)a;
    return pRes;
}

static inline bool color_quad_u8_notequals(const color_rgba* pLHS, const color_rgba* pRHS) {
    return (pLHS->m_c[0] != pRHS->m_c[0]) || (pLHS->m_c[1] != pRHS->m_c[1]) || (pLHS->m_c[2] != pRHS->m_c[2])
        || (pLHS->m_c[3] != pRHS->m_c[3]);
}

static inline vec4F* vec4F_set_scalar(vec4F* pV, float x) {
    pV->m_c[0] = x;
    pV->m_c[1] = x;
    pV->m_c[2] = x;
    pV->m_c[3] = x;
    return pV;
}

static inline vec4F* vec4F_set(vec4F* pV, float x, float y, float z, float w) {
    pV->m_c[0] = x;
    pV->m_c[1] = y;
    pV->m_c[2] = z;
    pV->m_c[3] = w;
    return pV;
}

static inline vec4F* vec4F_saturate_in_place(vec4F* pV) {
    pV->m_c[0] = saturate(pV->m_c[0]);
    pV->m_c[1] = saturate(pV->m_c[1]);
    pV->m_c[2] = saturate(pV->m_c[2]);
    pV->m_c[3] = saturate(pV->m_c[3]);
    return pV;
}

static inline vec4F vec4F_saturate(const vec4F* pV) {
    vec4F res;
    res.m_c[0] = saturate(pV->m_c[0]);
    res.m_c[1] = saturate(pV->m_c[1]);
    res.m_c[2] = saturate(pV->m_c[2]);
    res.m_c[3] = saturate(pV->m_c[3]);
    return res;
}

static inline vec4F vec4F_from_color(const color_rgba* pC) {
    vec4F res;
    vec4F_set(&res, pC->m_c[0], pC->m_c[1], pC->m_c[2], pC->m_c[3]);
    return res;
}

static inline vec4F vec4F_add(const vec4F* pLHS, const vec4F* pRHS) {
    vec4F res;
    vec4F_set(
        &res, pLHS->m_c[0] + pRHS->m_c[0], pLHS->m_c[1] + pRHS->m_c[1], pLHS->m_c[2] + pRHS->m_c[2],
        pLHS->m_c[3] + pRHS->m_c[3]
    );
    return res;
}

static inline vec4F vec4F_sub(const vec4F* pLHS, const vec4F* pRHS) {
    vec4F res;
    vec4F_set(
        &res, pLHS->m_c[0] - pRHS->m_c[0], pLHS->m_c[1] - pRHS->m_c[1], pLHS->m_c[2] - pRHS->m_c[2],
        pLHS->m_c[3] - pRHS->m_c[3]
    );
    return res;
}

static inline float vec4F_dot(const vec4F* pLHS, const vec4F* pRHS) {
    return pLHS->m_c[0] * pRHS->m_c[0] + pLHS->m_c[1] * pRHS->m_c[1] + pLHS->m_c[2] * pRHS->m_c[2]
        + pLHS->m_c[3] * pRHS->m_c[3];
}

static inline vec4F vec4F_mul(const vec4F* pLHS, float s) {
    vec4F res;
    vec4F_set(&res, pLHS->m_c[0] * s, pLHS->m_c[1] * s, pLHS->m_c[2] * s, pLHS->m_c[3] * s);
    return res;
}

static inline vec4F* vec4F_normalize_in_place(vec4F* pV) {
    float s = pV->m_c[0] * pV->m_c[0] + pV->m_c[1] * pV->m_c[1] + pV->m_c[2] * pV->m_c[2] + pV->m_c[3] * pV->m_c[3];
    if (s != 0.0f) {
        s = 1.0f / sqrtf(s);
        pV->m_c[0] *= s;
        pV->m_c[1] *= s;
        pV->m_c[2] *= s;
        pV->m_c[3] *= s;
    }
    return pV;
}

// Various BC7 tables
static constexpr std::uint32_t g_bc7_weights2[4] = { 0, 21, 43, 64 };
static constexpr std::uint32_t g_bc7_weights3[8] = { 0, 9, 18, 27, 37, 46, 55, 64 };
static constexpr std::uint32_t g_bc7_weights4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };

// Precomputed weight constants used during least fit determination. For each entry in g_bc7_weights[]: w * w, (1.0f -
// w) * w, (1.0f - w) * (1.0f - w), w A selector's weights as maddubs takes them: the bytes (64 - w, w) of selectors 0
// to 7 and of 8 to 15, nought past a table's last selector.
struct weight_pairs {
    alignas(16) std::int8_t m_lo[16];
    alignas(16) std::int8_t m_hi[16];
};

static constexpr weight_pairs make_weight_pairs(const std::uint32_t* pWeights, std::uint32_t n) {
    weight_pairs pairs{};
    for (std::uint32_t i = 0; i < n; i++) {
        std::int8_t* pPair = ((i < 8) ? pairs.m_lo : pairs.m_hi) + (i & 7) * 2;
        pPair[0] = (std::int8_t)(64 - pWeights[i]);
        pPair[1] = (std::int8_t)pWeights[i];
    }
    return pairs;
}

static constexpr weight_pairs g_bc7_weight_pairs2 = make_weight_pairs(g_bc7_weights2, 4);
static constexpr weight_pairs g_bc7_weight_pairs3 = make_weight_pairs(g_bc7_weights3, 8);
static constexpr weight_pairs g_bc7_weight_pairs4 = make_weight_pairs(g_bc7_weights4, 16);

// Ones over the lanes of a cell's pixels and nought past them, read from the sixteenth less the cell's count.
static const std::int32_t g_pixel_lanes[32] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };

static const float g_bc7_weights2x[4 * 4] = { 0.000000f, 0.000000f, 1.000000f, 0.000000f, 0.107666f, 0.220459f,
    0.451416f, 0.328125f, 0.451416f, 0.220459f, 0.107666f, 0.671875f, 1.000000f, 0.000000f, 0.000000f, 1.000000f };
static const float g_bc7_weights3x[8 * 4] = { 0.000000f, 0.000000f, 1.000000f, 0.000000f, 0.019775f, 0.120850f,
    0.738525f, 0.140625f, 0.079102f, 0.202148f, 0.516602f, 0.281250f, 0.177979f, 0.243896f, 0.334229f, 0.421875f,
    0.334229f, 0.243896f, 0.177979f, 0.578125f, 0.516602f, 0.202148f, 0.079102f, 0.718750f, 0.738525f, 0.120850f,
    0.019775f, 0.859375f, 1.000000f, 0.000000f, 0.000000f, 1.000000f };
static const float g_bc7_weights4x[16 * 4] = { 0.000000f, 0.000000f, 1.000000f, 0.000000f, 0.003906f, 0.058594f,
    0.878906f, 0.062500f, 0.019775f, 0.120850f, 0.738525f, 0.140625f, 0.041260f, 0.161865f, 0.635010f, 0.203125f,
    0.070557f, 0.195068f, 0.539307f, 0.265625f, 0.107666f, 0.220459f, 0.451416f, 0.328125f, 0.165039f, 0.241211f,
    0.352539f, 0.406250f, 0.219727f, 0.249023f, 0.282227f, 0.468750f, 0.282227f, 0.249023f, 0.219727f, 0.531250f,
    0.352539f, 0.241211f, 0.165039f, 0.593750f, 0.451416f, 0.220459f, 0.107666f, 0.671875f, 0.539307f, 0.195068f,
    0.070557f, 0.734375f, 0.635010f, 0.161865f, 0.041260f, 0.796875f, 0.738525f, 0.120850f, 0.019775f, 0.859375f,
    0.878906f, 0.058594f, 0.003906f, 0.937500f, 1.000000f, 0.000000f, 0.000000f, 1.000000f };

static constexpr std::uint8_t g_bc7_partition2[64 * 16] = { 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0, 1,
    0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1,
    1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 1, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0,
    0, 1, 0, 0, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 1, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0,
    0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1,
    1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 1, 1,
    1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0,
    0, 0, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0, 1, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 1, 0, 0, 0,
    0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1,
    1, 0, 0, 0, 1, 1, 1, 0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0, 1, 0,
    1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 0, 1, 1, 0, 0,
    1, 1, 1, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1,
    0, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 1, 0, 1, 0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 1, 1,
    0, 0, 1, 1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 0, 1, 0, 0, 1, 1, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0, 1, 0, 0, 1, 0,
    0, 1, 1, 0, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 0,
    1, 1, 1, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 1, 1, 0, 0,
    1, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 1, 0, 0, 0, 1, 1, 0, 1, 1, 0,
    0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 1, 1, 0, 1, 1, 0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1,
    0, 0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0,
    0, 1, 1, 0, 0, 1, 1, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 1, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 0, 0, 1, 1, 1, 0,
    0, 1, 1, 1, 0, 0, 0, 0, 1, 1, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1,
    0, 0, 0, 1, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 1, 0, 1, 1, 1 };

// A two-subset partition as lanes: ones over each pixel of its second subset.
struct partition_lanes {
    alignas(16) std::int32_t m_second[64][16];
};

static constexpr partition_lanes make_partition_lanes() {
    partition_lanes lanes{};
    for (std::uint32_t partition = 0; partition < 64; partition++) {
        for (std::uint32_t i = 0; i < 16; i++) {
            lanes.m_second[partition][i] = g_bc7_partition2[partition * 16 + i] ? -1 : 0;
        }
    }
    return lanes;
}

static constexpr partition_lanes g_bc7_partition2_lanes = make_partition_lanes();

static const std::uint8_t g_bc7_table_anchor_index_second_subset[64] = { 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2, 15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15,
    6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15 };

typedef struct {
    std::uint16_t m_error;
    std::uint8_t m_lo;
    std::uint8_t m_hi;
} endpoint_err;

static endpoint_err g_bc7_mode_1_optimal_endpoints[256][2]; // [c][pbit]
static const std::uint32_t BC7ENC_MODE_1_OPTIMAL_INDEX = 2;

static endpoint_err g_bc7_mode_7_optimal_endpoints[256][2][2]; // [c][pbit][hp][lp]
const std::uint32_t BC7E_MODE_7_OPTIMAL_INDEX = 1;

static float g_mode1_rgba_midpoints[64][2];
static float g_mode5_rgba_midpoints[128];
static float g_mode7_rgba_midpoints[32][2];

static bool g_initialized;

// Initialize the lookup table used for optimal single color compression in mode 1/7. Must be called before encoding.
void bc7enc_compress_block_init() {
    if (g_initialized) {
        return;
    }

    // Mode 7 endpoint midpoints
    for (std::uint32_t p = 0; p < 2; p++) {
        for (std::uint32_t i = 0; i < 32; i++) {
            std::uint32_t vl = ((i << 1) | p) << 2;
            vl |= (vl >> 6);
            float lo = vl / 255.0f;

            std::uint32_t vh = ((minimumi(31, (i + 1)) << 1) | p) << 2;
            vh |= (vh >> 6);
            float hi = vh / 255.0f;

            if (i == 31) {
                g_mode7_rgba_midpoints[i][p] = 1.0f;
            } else {
                g_mode7_rgba_midpoints[i][p] = (lo + hi) / 2.0f;
            }
        }
    }

    // Mode 1 endpoint midpoints
    for (std::uint32_t p = 0; p < 2; p++) {
        for (std::uint32_t i = 0; i < 64; i++) {
            std::uint32_t vl = ((i << 1) | p) << 1;
            vl |= (vl >> 7);
            float lo = vl / 255.0f;

            std::uint32_t vh = ((minimumi(63, (i + 1)) << 1) | p) << 1;
            vh |= (vh >> 7);
            float hi = vh / 255.0f;

            if (i == 63) {
                g_mode1_rgba_midpoints[i][p] = 1.0f;
            } else {
                g_mode1_rgba_midpoints[i][p] = (lo + hi) / 2.0f;
            }
        }
    }

    // Mode 5 endpoint midpoints
    for (std::uint32_t i = 0; i < 128; i++) {
        std::uint32_t vl = (i << 1);
        vl |= (vl >> 7);
        float lo = vl / 255.0f;

        std::uint32_t vh = minimumi(127, i + 1) << 1;
        vh |= (vh >> 7);
        float hi = vh / 255.0f;

        if (i == 127) {
            g_mode5_rgba_midpoints[i] = 1.0f;
        } else {
            g_mode5_rgba_midpoints[i] = (lo + hi) / 2.0f;
        }
    }

    // Mode 1
    for (std::int32_t c = 0; c < 256; c++) {
        for (std::uint32_t lp = 0; lp < 2; lp++) {
            endpoint_err best;
            best.m_error = (std::uint16_t)UINT16_MAX;
            for (std::uint32_t l = 0; l < 64; l++) {
                std::uint32_t low = ((l << 1) | lp) << 1;
                low |= (low >> 7);
                for (std::uint32_t h = 0; h < 64; h++) {
                    std::uint32_t high = ((h << 1) | lp) << 1;
                    high |= (high >> 7);
                    const std::int32_t k = (low * (64 - g_bc7_weights3[BC7ENC_MODE_1_OPTIMAL_INDEX])
                                               + high * g_bc7_weights3[BC7ENC_MODE_1_OPTIMAL_INDEX] + 32)
                        >> 6;
                    const std::int32_t err = (k - c) * (k - c);
                    if (err < best.m_error) {
                        best.m_error = (std::uint16_t)err;
                        best.m_lo = (std::uint8_t)l;
                        best.m_hi = (std::uint8_t)h;
                    }
                } // h
            } // l
            g_bc7_mode_1_optimal_endpoints[c][lp] = best;
        } // lp
    } // c

    // Mode 7: 555.1 2-bit indices
    for (std::int32_t c = 0; c < 256; c++) {
        for (std::uint32_t hp = 0; hp < 2; hp++) {
            for (std::uint32_t lp = 0; lp < 2; lp++) {
                endpoint_err best;
                best.m_error = (std::uint16_t)UINT16_MAX;
                best.m_lo = 0;
                best.m_hi = 0;

                for (std::uint32_t l = 0; l < 32; l++) {
                    std::uint32_t low = ((l << 1) | lp) << 2;
                    low |= (low >> 6);

                    for (std::uint32_t h = 0; h < 32; h++) {
                        std::uint32_t high = ((h << 1) | hp) << 2;
                        high |= (high >> 6);

                        const std::int32_t k = (low * (64 - g_bc7_weights2[BC7E_MODE_7_OPTIMAL_INDEX])
                                                   + high * g_bc7_weights2[BC7E_MODE_7_OPTIMAL_INDEX] + 32)
                            >> 6;

                        const std::int32_t err = (k - c) * (k - c);
                        if (err < best.m_error) {
                            best.m_error = (std::uint16_t)err;
                            best.m_lo = (std::uint8_t)l;
                            best.m_hi = (std::uint8_t)h;
                        }
                    } // h
                } // l

                g_bc7_mode_7_optimal_endpoints[c][hp][lp] = best;

            } // hp

        } // lp

    } // c

    g_initialized = true;
}

static void compute_least_squares_endpoints_rgba(
    std::uint32_t N,
    const std::uint8_t* pSelectors,
    const vec4F* pSelector_weights,
    vec4F* pXl,
    vec4F* pXh,
    const color_rgba* pColors
) {
    // Least squares using normal equations: http://www.cs.cornell.edu/~bindel/class/cs3220-s12/notes/lec10.pdf
    // I did this in matrix form first, expanded out all the ops, then optimized it a bit.
    float z00 = 0.0f, z01 = 0.0f, z10 = 0.0f, z11 = 0.0f;
    float q00_r = 0.0f, q10_r = 0.0f, t_r = 0.0f;
    float q00_g = 0.0f, q10_g = 0.0f, t_g = 0.0f;
    float q00_b = 0.0f, q10_b = 0.0f, t_b = 0.0f;
    float q00_a = 0.0f, q10_a = 0.0f, t_a = 0.0f;
    for (std::uint32_t i = 0; i < N; i++) {
        const std::uint32_t sel = pSelectors[i];
        z00 += pSelector_weights[sel].m_c[0];
        z10 += pSelector_weights[sel].m_c[1];
        z11 += pSelector_weights[sel].m_c[2];
        float w = pSelector_weights[sel].m_c[3];
        q00_r += w * pColors[i].m_c[0];
        t_r += pColors[i].m_c[0];
        q00_g += w * pColors[i].m_c[1];
        t_g += pColors[i].m_c[1];
        q00_b += w * pColors[i].m_c[2];
        t_b += pColors[i].m_c[2];
        q00_a += w * pColors[i].m_c[3];
        t_a += pColors[i].m_c[3];
    }

    q10_r = t_r - q00_r;
    q10_g = t_g - q00_g;
    q10_b = t_b - q00_b;
    q10_a = t_a - q00_a;

    z01 = z10;

    float det = z00 * z11 - z01 * z10;
    if (det != 0.0f) {
        det = 1.0f / det;
    }

    float iz00, iz01, iz10, iz11;
    iz00 = z11 * det;
    iz01 = -z01 * det;
    iz10 = -z10 * det;
    iz11 = z00 * det;

    pXl->m_c[0] = (float)(iz00 * q00_r + iz01 * q10_r);
    pXh->m_c[0] = (float)(iz10 * q00_r + iz11 * q10_r);
    pXl->m_c[1] = (float)(iz00 * q00_g + iz01 * q10_g);
    pXh->m_c[1] = (float)(iz10 * q00_g + iz11 * q10_g);
    pXl->m_c[2] = (float)(iz00 * q00_b + iz01 * q10_b);
    pXh->m_c[2] = (float)(iz10 * q00_b + iz11 * q10_b);
    pXl->m_c[3] = (float)(iz00 * q00_a + iz01 * q10_a);
    pXh->m_c[3] = (float)(iz10 * q00_a + iz11 * q10_a);

    for (std::uint32_t c = 0; c < 4; c++) {
        if ((pXl->m_c[c] < 0.0f) || (pXh->m_c[c] > 255.0f)) {
            std::uint32_t lo_v = UINT32_MAX, hi_v = 0;
            for (std::uint32_t i = 0; i < N; i++) {
                lo_v = minimumu(lo_v, pColors[i].m_c[c]);
                hi_v = maximumu(hi_v, pColors[i].m_c[c]);
            }

            if (lo_v == hi_v) {
                pXl->m_c[c] = (float)lo_v;
                pXh->m_c[c] = (float)hi_v;
            }
        }
    }
}

// pColorsF is pColors as floats, a pixel a vector (color_cell_compression). Every sum is a lane, z00, z10 and z11 of
// one vector and a channel of the others, and adds a pixel at a time: the sums a walk a channel at a time made.
static void compute_least_squares_endpoints_rgb(
    std::uint32_t N,
    const std::uint8_t* pSelectors,
    const vec4F* pSelector_weights,
    vec4F* pXl,
    vec4F* pXh,
    const color_rgba* pColors,
    const __m128* pColorsF
) {
    __m128 z = _mm_setzero_ps(), q00 = _mm_setzero_ps(), t = _mm_setzero_ps();
    for (std::uint32_t i = 0; i < N; i++) {
        const __m128 weights = _mm_loadu_ps(pSelector_weights[pSelectors[i]].m_c);
        z = _mm_add_ps(z, weights);
        q00 = _mm_add_ps(q00, _mm_mul_ps(_mm_shuffle_ps(weights, weights, _MM_SHUFFLE(3, 3, 3, 3)), pColorsF[i]));
        t = _mm_add_ps(t, pColorsF[i]);
    }

    const __m128 q10 = _mm_sub_ps(t, q00);

    vec4F sums;
    _mm_storeu_ps(sums.m_c, z);
    const float z00 = sums.m_c[0], z10 = sums.m_c[1], z11 = sums.m_c[2];
    const float z01 = z10;

    float det = z00 * z11 - z01 * z10;
    if (det != 0.0f) {
        det = 1.0f / det;
    }

    float iz00, iz01, iz10, iz11;
    iz00 = z11 * det;
    iz01 = -z01 * det;
    iz10 = -z10 * det;
    iz11 = z00 * det;

    _mm_storeu_ps(pXl->m_c, _mm_add_ps(_mm_mul_ps(_mm_set1_ps(iz00), q00), _mm_mul_ps(_mm_set1_ps(iz01), q10)));
    _mm_storeu_ps(pXh->m_c, _mm_add_ps(_mm_mul_ps(_mm_set1_ps(iz10), q00), _mm_mul_ps(_mm_set1_ps(iz11), q10)));
    pXl->m_c[3] = 255.0f;
    pXh->m_c[3] = 255.0f;

    for (std::uint32_t c = 0; c < 3; c++) {
        if ((pXl->m_c[c] < 0.0f) || (pXh->m_c[c] > 255.0f)) {
            std::uint32_t lo_v = UINT32_MAX, hi_v = 0;
            for (std::uint32_t i = 0; i < N; i++) {
                lo_v = minimumu(lo_v, pColors[i].m_c[c]);
                hi_v = maximumu(hi_v, pColors[i].m_c[c]);
            }

            if (lo_v == hi_v) {
                pXl->m_c[c] = (float)lo_v;
                pXh->m_c[c] = (float)hi_v;
            }
        }
    }
}

static void compute_least_squares_endpoints_a(
    std::uint32_t N,
    const std::uint8_t* pSelectors,
    const vec4F* pSelector_weights,
    float* pXl,
    float* pXh,
    const color_rgba* pColors
) {
    // Least squares using normal equations: http://www.cs.cornell.edu/~bindel/class/cs3220-s12/notes/lec10.pdf
    // I did this in matrix form first, expanded out all the ops, then optimized it a bit.
    float z00 = 0.0f, z01 = 0.0f, z10 = 0.0f, z11 = 0.0f;
    float q00_a = 0.0f, q10_a = 0.0f, t_a = 0.0f;
    for (std::uint32_t i = 0; i < N; i++) {
        const std::uint32_t sel = pSelectors[i];

        z00 += pSelector_weights[sel].m_c[0];
        z10 += pSelector_weights[sel].m_c[1];
        z11 += pSelector_weights[sel].m_c[2];

        float w = pSelector_weights[sel].m_c[3];

        q00_a += w * pColors[i].m_c[3];
        t_a += pColors[i].m_c[3];
    }

    q10_a = t_a - q00_a;

    z01 = z10;

    float det = z00 * z11 - z01 * z10;
    if (det != 0.0f) {
        det = 1.0f / det;
    }

    float iz00, iz01, iz10, iz11;
    iz00 = z11 * det;
    iz01 = -z01 * det;
    iz10 = -z10 * det;
    iz11 = z00 * det;

    *pXl = (float)(iz00 * q00_a + iz01 * q10_a);
    *pXh = (float)(iz10 * q00_a + iz11 * q10_a);

    if ((*pXl < 0.0f) || (*pXh > 255.0f)) {
        std::uint32_t lo_v = UINT32_MAX, hi_v = 0;
        for (std::uint32_t i = 0; i < N; i++) {
            lo_v = minimumu(lo_v, pColors[i].m_c[3]);
            hi_v = maximumu(hi_v, pColors[i].m_c[3]);
        }

        if (lo_v == hi_v) {
            *pXl = (float)lo_v;
            *pXh = (float)hi_v;
        }
    }
}

struct color_cell_compressor_params {
    std::uint32_t m_num_pixels;
    const color_rgba* m_pPixels;
    std::uint32_t m_num_selector_weights;
    const vec4F* m_pSelector_weightsx;
    std::uint32_t m_comp_bits;
    std::uint32_t m_weights[4];
    bool m_has_alpha;
    bool m_has_pbits;
    bool m_endpoints_share_pbit;
    bool m_perceptual;
};

struct color_cell_compressor_results {
    std::uint64_t m_best_overall_err;
    color_rgba m_low_endpoint;
    color_rgba m_high_endpoint;
    std::uint32_t m_pbits[2];
    std::uint8_t* m_pSelectors;
    std::uint8_t* m_pSelectors_temp;
};

static inline color_rgba scale_color(const color_rgba* pC, const color_cell_compressor_params* pParams) {
    color_rgba results;

    const std::uint32_t n = pParams->m_comp_bits + (pParams->m_has_pbits ? 1 : 0);
    assert((n >= 4) && (n <= 8));

    for (std::uint32_t i = 0; i < 4; i++) {
        std::uint32_t v = pC->m_c[i] << (8 - n);
        v |= (v >> n);
        assert(v <= 255);
        results.m_c[i] = (std::uint8_t)(v);
    }

    return results;
}

static inline std::uint64_t compute_color_distance_rgb(
    const color_rgba* pE1,
    const color_rgba* pE2,
    bool perceptual,
    const std::uint32_t weights[4]
) {
    std::int32_t dr, dg, db;

    if (perceptual) {
        const std::int32_t l1 = pE1->m_c[0] * 109 + pE1->m_c[1] * 366 + pE1->m_c[2] * 37;
        const std::int32_t cr1 = ((std::int32_t)pE1->m_c[0] << 9) - l1;
        const std::int32_t cb1 = ((std::int32_t)pE1->m_c[2] << 9) - l1;
        const std::int32_t l2 = pE2->m_c[0] * 109 + pE2->m_c[1] * 366 + pE2->m_c[2] * 37;
        const std::int32_t cr2 = ((std::int32_t)pE2->m_c[0] << 9) - l2;
        const std::int32_t cb2 = ((std::int32_t)pE2->m_c[2] << 9) - l2;
        dr = (l1 - l2) >> 8;
        dg = (cr1 - cr2) >> 8;
        db = (cb1 - cb2) >> 8;
    } else {
        dr = (std::int32_t)pE1->m_c[0] - (std::int32_t)pE2->m_c[0];
        dg = (std::int32_t)pE1->m_c[1] - (std::int32_t)pE2->m_c[1];
        db = (std::int32_t)pE1->m_c[2] - (std::int32_t)pE2->m_c[2];
    }

    return weights[0] * (std::uint32_t)(dr * dr) + weights[1] * (std::uint32_t)(dg * dg)
        + weights[2] * (std::uint32_t)(db * db);
}

static inline std::uint64_t compute_color_distance_rgba(
    const color_rgba* pE1,
    const color_rgba* pE2,
    bool perceptual,
    const std::uint32_t weights[4]
) {
    std::int32_t da = (std::int32_t)pE1->m_c[3] - (std::int32_t)pE2->m_c[3];
    return compute_color_distance_rgb(pE1, pE2, perceptual, weights) + (weights[3] * (std::uint32_t)(da * da));
}

static std::uint64_t pack_mode1_to_one_color(
    const color_cell_compressor_params* pParams,
    color_cell_compressor_results* pResults,
    std::uint32_t r,
    std::uint32_t g,
    std::uint32_t b,
    std::uint8_t* pSelectors
) {
    std::uint32_t best_err = UINT_MAX;
    std::uint32_t best_p = 0;

    for (std::uint32_t p = 0; p < 2; p++) {
        std::uint32_t err = g_bc7_mode_1_optimal_endpoints[r][p].m_error + g_bc7_mode_1_optimal_endpoints[g][p].m_error
            + g_bc7_mode_1_optimal_endpoints[b][p].m_error;
        if (err < best_err) {
            best_err = err;
            best_p = p;
            if (!best_err) {
                break;
            }
        }
    }

    const endpoint_err* pEr = &g_bc7_mode_1_optimal_endpoints[r][best_p];
    const endpoint_err* pEg = &g_bc7_mode_1_optimal_endpoints[g][best_p];
    const endpoint_err* pEb = &g_bc7_mode_1_optimal_endpoints[b][best_p];

    color_quad_u8_set(&pResults->m_low_endpoint, pEr->m_lo, pEg->m_lo, pEb->m_lo, 0);
    color_quad_u8_set(&pResults->m_high_endpoint, pEr->m_hi, pEg->m_hi, pEb->m_hi, 0);
    pResults->m_pbits[0] = best_p;
    pResults->m_pbits[1] = 0;

    memset(pSelectors, BC7ENC_MODE_1_OPTIMAL_INDEX, pParams->m_num_pixels);

    color_rgba p;
    for (std::uint32_t i = 0; i < 3; i++) {
        std::uint32_t low = ((pResults->m_low_endpoint.m_c[i] << 1) | pResults->m_pbits[0]) << 1;
        low |= (low >> 7);

        std::uint32_t high = ((pResults->m_high_endpoint.m_c[i] << 1) | pResults->m_pbits[0]) << 1;
        high |= (high >> 7);

        p.m_c[i] = (std::uint8_t)((low * (64 - g_bc7_weights3[BC7ENC_MODE_1_OPTIMAL_INDEX])
                                      + high * g_bc7_weights3[BC7ENC_MODE_1_OPTIMAL_INDEX] + 32)
            >> 6);
    }
    p.m_c[3] = 255;

    std::uint64_t total_err = 0;
    for (std::uint32_t i = 0; i < pParams->m_num_pixels; i++) {
        total_err += compute_color_distance_rgb(&p, &pParams->m_pPixels[i], pParams->m_perceptual, pParams->m_weights);
    }

    pResults->m_best_overall_err = total_err;

    return total_err;
}

static std::uint64_t pack_mode7_to_one_color(
    const color_cell_compressor_params* pParams,
    color_cell_compressor_results* pResults,
    std::uint32_t r,
    std::uint32_t g,
    std::uint32_t b,
    std::uint32_t a,
    std::uint8_t* pSelectors,
    std::uint32_t num_pixels,
    const color_rgba* pPixels
) {
    std::uint32_t best_err = UINT_MAX;
    std::uint32_t best_p = 0;

    for (std::uint32_t p = 0; p < 4; p++) {
        std::uint32_t hi_p = p >> 1;
        std::uint32_t lo_p = p & 1;
        std::uint32_t err = g_bc7_mode_7_optimal_endpoints[r][hi_p][lo_p].m_error
            + g_bc7_mode_7_optimal_endpoints[g][hi_p][lo_p].m_error
            + g_bc7_mode_7_optimal_endpoints[b][hi_p][lo_p].m_error
            + g_bc7_mode_7_optimal_endpoints[a][hi_p][lo_p].m_error;
        if (err < best_err) {
            best_err = err;
            best_p = p;
            if (!best_err) {
                break;
            }
        }
    }

    std::uint32_t best_hi_p = best_p >> 1;
    std::uint32_t best_lo_p = best_p & 1;

    const endpoint_err* pEr = &g_bc7_mode_7_optimal_endpoints[r][best_hi_p][best_lo_p];
    const endpoint_err* pEg = &g_bc7_mode_7_optimal_endpoints[g][best_hi_p][best_lo_p];
    const endpoint_err* pEb = &g_bc7_mode_7_optimal_endpoints[b][best_hi_p][best_lo_p];
    const endpoint_err* pEa = &g_bc7_mode_7_optimal_endpoints[a][best_hi_p][best_lo_p];

    color_quad_u8_set(&pResults->m_low_endpoint, pEr->m_lo, pEg->m_lo, pEb->m_lo, pEa->m_lo);
    color_quad_u8_set(&pResults->m_high_endpoint, pEr->m_hi, pEg->m_hi, pEb->m_hi, pEa->m_hi);
    pResults->m_pbits[0] = best_lo_p;
    pResults->m_pbits[1] = best_hi_p;

    for (std::uint32_t i = 0; i < num_pixels; i++) {
        pSelectors[i] = (std::uint8_t)BC7E_MODE_7_OPTIMAL_INDEX;
    }

    color_rgba p;

    for (std::uint32_t i = 0; i < 4; i++) {
        std::uint32_t low = (pResults->m_low_endpoint.m_c[i] << 1) | pResults->m_pbits[0];
        std::uint32_t high = (pResults->m_high_endpoint.m_c[i] << 1) | pResults->m_pbits[1];

        low = (low << 2) | (low >> 6);
        high = (high << 2) | (high >> 6);

        p.m_c[i] = (std::uint8_t)((low * (64 - g_bc7_weights2[BC7E_MODE_7_OPTIMAL_INDEX])
                                      + high * g_bc7_weights2[BC7E_MODE_7_OPTIMAL_INDEX] + 32)
            >> 6);
    }

    std::uint64_t total_err = 0;
    for (std::uint32_t i = 0; i < num_pixels; i++) {
        total_err += compute_color_distance_rgba(&p, &pPixels[i], pParams->m_perceptual, pParams->m_weights);
    }

    pResults->m_best_overall_err = total_err;

    return total_err;
}

static inline std::uint32_t hsum_epi32(__m128i v) {
    v = _mm_add_epi32(v, _mm_srli_si128(v, 8));
    v = _mm_add_epi32(v, _mm_srli_si128(v, 4));
    return (std::uint32_t)_mm_cvtsi128_si32(v);
}

static inline std::uint64_t hsum_epi64(__m128i v) {
    return (std::uint64_t)_mm_cvtsi128_si64(v) + (std::uint64_t)_mm_extract_epi64(v, 1);
}

// The luma, 109 R + 366 G + 37 B, of four colors widened to 16 bits a channel, two a half.
static inline __m128i luma_of(__m128i lo, __m128i hi) {
    const __m128i weights = _mm_setr_epi16(109, 366, 37, 0, 109, 366, 37, 0);
    return _mm_hadd_epi32(_mm_madd_epi16(lo, weights), _mm_madd_epi16(hi, weights));
}

// The squares of 32-bit lanes that fit 16 signed bits.
static inline __m128i square_epi32(__m128i v) {
    v = _mm_and_si128(v, _mm_set1_epi32(0xFFFF));
    return _mm_madd_epi16(v, v);
}

// Four pixels' luma and their two chroma differences, as an error in YCbCr takes them, 32 bits each.
struct ycbcr {
    __m128i m_l, m_cr, m_cb;
};

static inline ycbcr ycbcr_of(__m128i pixels) {
    const __m128i byte = _mm_set1_epi32(0xFF);
    ycbcr res;
    res.m_l = luma_of(_mm_cvtepu8_epi16(pixels), _mm_unpackhi_epi8(pixels, _mm_setzero_si128()));
    res.m_cr = _mm_sub_epi32(_mm_slli_epi32(_mm_and_si128(pixels, byte), 9), res.m_l);
    res.m_cb = _mm_sub_epi32(_mm_slli_epi32(_mm_and_si128(_mm_srli_epi32(pixels, 16), byte), 9), res.m_l);
    return res;
}

// A channel's palette, eight entries of 16 bits: its two ends, a pair of bytes in every lane, weighed by eight
// selectors' pairs.
static inline __m128i palette_of(__m128i ends, __m128i pairs) {
    return _mm_srli_epi16(_mm_add_epi16(_mm_maddubs_epi16(ends, pairs), _mm_set1_epi16(32)), 6);
}

// Sixteen colors as pixels lie, four a vector, from their four channels of sixteen bytes each.
static inline void interleave_rgba(__m128i r, __m128i g, __m128i b, __m128i a, __m128i pColors[4]) {
    const __m128i rg_lo = _mm_unpacklo_epi8(r, g), rg_hi = _mm_unpackhi_epi8(r, g);
    const __m128i ba_lo = _mm_unpacklo_epi8(b, a), ba_hi = _mm_unpackhi_epi8(b, a);
    pColors[0] = _mm_unpacklo_epi16(rg_lo, ba_lo);
    pColors[1] = _mm_unpackhi_epi16(rg_lo, ba_lo);
    pColors[2] = _mm_unpacklo_epi16(rg_hi, ba_hi);
    pColors[3] = _mm_unpackhi_epi16(rg_hi, ba_hi);
}

// Four pixels' squared differences from four colors, each channel's weighed by its 16 bits of `weights` and the four
// summed a pixel. A weight times a difference stays in 16 signed bits and the sum in 31, the weights of an error in
// RGB(A) being 128 at most (bc7enc_compress_block).
static inline __m128i weighted_distance(__m128i colors, __m128i pixels, __m128i weights) {
    const __m128i d = _mm_or_si128(_mm_subs_epu8(colors, pixels), _mm_subs_epu8(pixels, colors));
    const __m128i d_lo = _mm_cvtepu8_epi16(d);
    const __m128i d_hi = _mm_unpackhi_epi8(d, _mm_setzero_si128());
    return _mm_hadd_epi32(
        _mm_madd_epi16(d_lo, _mm_mullo_epi16(d_lo, weights)), _mm_madd_epi16(d_hi, _mm_mullo_epi16(d_hi, weights))
    );
}

// The weights of an error in RGB(A) as weighted_distance takes them, the alpha's nought where a cell holds none.
static inline __m128i distance_weights(const std::uint32_t pWeights[4], bool has_alpha) {
    const std::int16_t wa = has_alpha ? (std::int16_t)pWeights[3] : (std::int16_t)0;
    return _mm_setr_epi16(
        (std::int16_t)pWeights[0], (std::int16_t)pWeights[1], (std::int16_t)pWeights[2], wa, (std::int16_t)pWeights[0],
        (std::int16_t)pWeights[1], (std::int16_t)pWeights[2], wa
    );
}

// A cell's pixels, four a vector, with pixels of nought past its last.
static inline void load_cell_pixels(const color_cell_compressor_params* pParams, __m128i pPixels[4]) {
    const std::uint32_t num_pixels = pParams->m_num_pixels;
    assert((num_pixels >= 1) && (num_pixels <= 16));

    color_rgba padded[16];
    const color_rgba* pSrc = pParams->m_pPixels;
    if (num_pixels < 16) {
        memset(padded, 0, sizeof(padded));
        memcpy(padded, pSrc, num_pixels * sizeof(color_rgba));
        pSrc = padded;
    }
    for (std::uint32_t k = 0; k < 4; k++) {
        pPixels[k] = _mm_loadu_si128((const __m128i*)(pSrc + k * 4));
    }
}

// The selectors of a cell's pixels between two endpoints in YCbCr(A) error, and their error summed: a pixel's selector
// is the palette entry nearest it, the first of them on a tie, every entry tried. Sixteen pixels against an entry at
// once, each value the one the walk made a pixel and an entry at a time, which made each entry's luma and chroma again
// for every pixel.
static std::uint64_t find_selectors_ycbcr(
    const color_rgba* pMin,
    const color_rgba* pMax,
    const color_cell_compressor_params* pParams,
    std::uint8_t* pSelectors
) {
    const std::uint32_t N = pParams->m_num_selector_weights;
    const std::uint32_t num_pixels = pParams->m_num_pixels;
    assert((N == 4) || (N == 8) || (N == 16));

    const __m128i zero = _mm_setzero_si128();

    // The palette's sixteen entries as pixels, and their luma, their two chroma differences and their alpha a lane
    // each.
    const weight_pairs* pPairs
        = (N == 16) ? &g_bc7_weight_pairs4 : ((N == 8) ? &g_bc7_weight_pairs3 : &g_bc7_weight_pairs2);
    const __m128i pairs_lo = _mm_load_si128((const __m128i*)pPairs->m_lo);
    const __m128i pairs_hi = _mm_load_si128((const __m128i*)pPairs->m_hi);
    __m128i palette[4];
    for (std::uint32_t c = 0; c < 4; c++) {
        const __m128i ends = _mm_set1_epi16((std::int16_t)(pMin->m_c[c] | (pMax->m_c[c] << 8)));
        palette[c] = _mm_packus_epi16(palette_of(ends, pairs_lo), palette_of(ends, pairs_hi));
    }
    __m128i entries[4];
    interleave_rgba(palette[0], palette[1], palette[2], palette[3], entries);
    alignas(16) std::int32_t entry_l[16], entry_cr[16], entry_cb[16], entry_a[16];
    for (std::uint32_t k = 0; k < 4; k++) {
        const ycbcr entry = ycbcr_of(entries[k]);
        _mm_store_si128((__m128i*)(entry_l + k * 4), entry.m_l);
        _mm_store_si128((__m128i*)(entry_cr + k * 4), entry.m_cr);
        _mm_store_si128((__m128i*)(entry_cb + k * 4), entry.m_cb);
        _mm_store_si128((__m128i*)(entry_a + k * 4), _mm_srli_epi32(entries[k], 24));
    }

    __m128i pixels[4], pixel_a[4];
    ycbcr pixel[4];
    load_cell_pixels(pParams, pixels);
    for (std::uint32_t k = 0; k < 4; k++) {
        pixel[k] = ycbcr_of(pixels[k]);
        pixel_a[k] = _mm_srli_epi32(pixels[k], 24);
    }

    // A pixel's error stands in 31 bits, the weights being what bc7enc_compress_block gives.
    const std::uint32_t* pW = pParams->m_weights;
    const __m128i weight_l = _mm_set1_epi32((std::int32_t)pW[0]), weight_cr = _mm_set1_epi32((std::int32_t)pW[1]),
                  weight_cb = _mm_set1_epi32((std::int32_t)pW[2]);
    const __m128i weight_a = _mm_set1_epi32(pParams->m_has_alpha ? (std::int32_t)pW[3] : 0);
    __m128i best[4], sels[4];
    for (std::uint32_t j = 0; j < N; j++) {
        const __m128i l = _mm_set1_epi32(entry_l[j]), cr = _mm_set1_epi32(entry_cr[j]),
                      cb = _mm_set1_epi32(entry_cb[j]), a = _mm_set1_epi32(entry_a[j]);
        for (std::uint32_t k = 0; k < 4; k++) {
            const __m128i dl = _mm_srai_epi32(_mm_sub_epi32(l, pixel[k].m_l), 8);
            const __m128i dcr = _mm_srai_epi32(_mm_sub_epi32(cr, pixel[k].m_cr), 8);
            const __m128i dcb = _mm_srai_epi32(_mm_sub_epi32(cb, pixel[k].m_cb), 8);
            const __m128i da = _mm_sub_epi32(a, pixel_a[k]);
            const __m128i err = _mm_add_epi32(
                _mm_add_epi32(
                    _mm_mullo_epi32(square_epi32(dl), weight_l), _mm_mullo_epi32(square_epi32(dcr), weight_cr)
                ),
                _mm_add_epi32(
                    _mm_mullo_epi32(square_epi32(dcb), weight_cb), _mm_mullo_epi32(square_epi32(da), weight_a)
                )
            );
            if (!j) {
                best[k] = err;
                sels[k] = zero;
            } else {
                const __m128i nearer = _mm_cmpgt_epi32(best[k], err);
                best[k] = _mm_min_epi32(best[k], err);
                sels[k] = _mm_blendv_epi8(sels[k], _mm_set1_epi32((std::int32_t)j), nearer);
            }
        }
    }

    std::uint8_t selectors[16];
    _mm_storeu_si128(
        (__m128i*)selectors, _mm_packus_epi16(_mm_packs_epi32(sels[0], sels[1]), _mm_packs_epi32(sels[2], sels[3]))
    );
    memcpy(pSelectors, selectors, num_pixels);

    __m128i total = zero;
    for (std::uint32_t k = 0; k < 4; k++) {
        const __m128i err
            = _mm_and_si128(best[k], _mm_loadu_si128((const __m128i*)(g_pixel_lanes + 16 - num_pixels + k * 4)));
        total
            = _mm_add_epi64(_mm_add_epi64(total, _mm_cvtepu32_epi64(err)), _mm_cvtepu32_epi64(_mm_srli_si128(err, 8)));
    }
    return hsum_epi64(total);
}

// The selectors of a cell's pixels between two endpoints in RGB(A) error, and their error summed: a pixel's selector
// is the one its projection on the endpoints' line lands on or the one under it, whichever interpolated color is the
// nearer, the upper on a tie. Sixteen pixels at once, a cell of fewer padded, each value the one the search made a
// pixel at a time: the palette a channel a table, sixteen selectors' colors a shuffle.
static std::uint64_t find_selectors_rgba(
    const color_rgba* pMin,
    const color_rgba* pMax,
    const color_cell_compressor_params* pParams,
    std::uint8_t* pSelectors
) {
    const std::uint32_t N = pParams->m_num_selector_weights;
    const std::uint32_t num_pixels = pParams->m_num_pixels;
    assert((N == 4) || (N == 8) || (N == 16));

    const weight_pairs* pPairs
        = (N == 16) ? &g_bc7_weight_pairs4 : ((N == 8) ? &g_bc7_weight_pairs3 : &g_bc7_weight_pairs2);
    const __m128i pairs_lo = _mm_load_si128((const __m128i*)pPairs->m_lo);
    const __m128i pairs_hi = _mm_load_si128((const __m128i*)pPairs->m_hi);
    __m128i palette[4];
    for (std::uint32_t c = 0; c < 4; c++) {
        const __m128i ends = _mm_set1_epi16((std::int16_t)(pMin->m_c[c] | (pMax->m_c[c] << 8)));
        palette[c] = _mm_packus_epi16(palette_of(ends, pairs_lo), palette_of(ends, pairs_hi));
    }

    // A cell with no alpha projects and measures on three channels: the fourth's step and weight are nought.
    const std::int32_t lr = pMin->m_c[0], lg = pMin->m_c[1], lb = pMin->m_c[2],
                       la = pParams->m_has_alpha ? pMin->m_c[3] : 0;
    const std::int32_t dr = pMax->m_c[0] - lr, dg = pMax->m_c[1] - lg, db = pMax->m_c[2] - lb,
                       da = pParams->m_has_alpha ? (pMax->m_c[3] - la) : 0;
    const float f = N / (float)(squarei(dr) + squarei(dg) + squarei(db) + squarei(da) + .00000125f);

    const __m128i zero = _mm_setzero_si128();
    const __m128i low = _mm_setr_epi16(
        (std::int16_t)lr, (std::int16_t)lg, (std::int16_t)lb, (std::int16_t)la, (std::int16_t)lr, (std::int16_t)lg,
        (std::int16_t)lb, (std::int16_t)la
    );
    const __m128i step = _mm_setr_epi16(
        (std::int16_t)dr, (std::int16_t)dg, (std::int16_t)db, (std::int16_t)da, (std::int16_t)dr, (std::int16_t)dg,
        (std::int16_t)db, (std::int16_t)da
    );
    const __m128 scale = _mm_set1_ps(f);
    const __m128 half = _mm_set1_ps(.5f);
    const __m128i sel_least = _mm_set1_epi32(1);
    const __m128i sel_most = _mm_set1_epi32((std::int32_t)N - 1);

    __m128i pixels[4], sels[4];
    load_cell_pixels(pParams, pixels);
    for (std::uint32_t k = 0; k < 4; k++) {
        const __m128i along_lo = _mm_madd_epi16(_mm_sub_epi16(_mm_cvtepu8_epi16(pixels[k]), low), step);
        const __m128i along_hi = _mm_madd_epi16(_mm_sub_epi16(_mm_unpackhi_epi8(pixels[k], zero), low), step);
        const __m128i sel = _mm_cvttps_epi32(
            _mm_add_ps(_mm_mul_ps(_mm_cvtepi32_ps(_mm_hadd_epi32(along_lo, along_hi)), scale), half)
        );
        sels[k] = _mm_min_epi32(_mm_max_epi32(sel, sel_least), sel_most);
    }
    const __m128i sel = _mm_packus_epi16(_mm_packs_epi32(sels[0], sels[1]), _mm_packs_epi32(sels[2], sels[3]));
    const __m128i sel_under = _mm_sub_epi8(sel, _mm_set1_epi8(1));

    // A selector's color and the one under it's for each pixel.
    __m128i colors[4], colors_under[4];
    interleave_rgba(
        _mm_shuffle_epi8(palette[0], sel), _mm_shuffle_epi8(palette[1], sel), _mm_shuffle_epi8(palette[2], sel),
        _mm_shuffle_epi8(palette[3], sel), colors
    );
    interleave_rgba(
        _mm_shuffle_epi8(palette[0], sel_under), _mm_shuffle_epi8(palette[1], sel_under),
        _mm_shuffle_epi8(palette[2], sel_under), _mm_shuffle_epi8(palette[3], sel_under), colors_under
    );

    const __m128i weights = distance_weights(pParams->m_weights, pParams->m_has_alpha);
    __m128i total = zero;
    __m128i under[4];
    for (std::uint32_t k = 0; k < 4; k++) {
        const __m128i err = weighted_distance(colors[k], pixels[k], weights);
        const __m128i err_under = weighted_distance(colors_under[k], pixels[k], weights);
        under[k] = _mm_cmpgt_epi32(err, err_under);
        const __m128i lanes = _mm_loadu_si128((const __m128i*)(g_pixel_lanes + 16 - num_pixels + k * 4));
        total = _mm_add_epi32(total, _mm_and_si128(_mm_min_epi32(err, err_under), lanes));
    }

    // A lane that takes the selector under is all ones, which is one less a byte.
    const __m128i best
        = _mm_add_epi8(sel, _mm_packs_epi16(_mm_packs_epi32(under[0], under[1]), _mm_packs_epi32(under[2], under[3])));
    std::uint8_t selectors[16];
    _mm_storeu_si128((__m128i*)selectors, best);
    memcpy(pSelectors, selectors, num_pixels);

    return hsum_epi32(total);
}

static void evaluate_solution(
    const color_rgba* pLow,
    const color_rgba* pHigh,
    const std::uint32_t pbits[2],
    const color_cell_compressor_params* pParams,
    color_cell_compressor_results* pResults
) {
    color_rgba quantMinColor = *pLow;
    color_rgba quantMaxColor = *pHigh;

    if (pParams->m_has_pbits) {
        std::uint32_t minPBit, maxPBit;

        if (pParams->m_endpoints_share_pbit) {
            maxPBit = minPBit = pbits[0];
        } else {
            minPBit = pbits[0];
            maxPBit = pbits[1];
        }

        quantMinColor.m_c[0] = (std::uint8_t)((pLow->m_c[0] << 1) | minPBit);
        quantMinColor.m_c[1] = (std::uint8_t)((pLow->m_c[1] << 1) | minPBit);
        quantMinColor.m_c[2] = (std::uint8_t)((pLow->m_c[2] << 1) | minPBit);
        quantMinColor.m_c[3] = (std::uint8_t)((pLow->m_c[3] << 1) | minPBit);

        quantMaxColor.m_c[0] = (std::uint8_t)((pHigh->m_c[0] << 1) | maxPBit);
        quantMaxColor.m_c[1] = (std::uint8_t)((pHigh->m_c[1] << 1) | maxPBit);
        quantMaxColor.m_c[2] = (std::uint8_t)((pHigh->m_c[2] << 1) | maxPBit);
        quantMaxColor.m_c[3] = (std::uint8_t)((pHigh->m_c[3] << 1) | maxPBit);
    }

    color_rgba actualMinColor = scale_color(&quantMinColor, pParams);
    color_rgba actualMaxColor = scale_color(&quantMaxColor, pParams);

    const std::uint64_t total_err = pParams->m_perceptual
        ? find_selectors_ycbcr(&actualMinColor, &actualMaxColor, pParams, pResults->m_pSelectors_temp)
        : find_selectors_rgba(&actualMinColor, &actualMaxColor, pParams, pResults->m_pSelectors_temp);

    if (total_err < pResults->m_best_overall_err) {
        pResults->m_best_overall_err = total_err;

        pResults->m_low_endpoint = *pLow;
        pResults->m_high_endpoint = *pHigh;

        pResults->m_pbits[0] = pbits[0];
        pResults->m_pbits[1] = pbits[1];

        memcpy(
            pResults->m_pSelectors, pResults->m_pSelectors_temp,
            sizeof(pResults->m_pSelectors[0]) * pParams->m_num_pixels
        );
    }
}

static void fixDegenerateEndpoints(
    std::uint32_t mode,
    color_rgba* pTrialMinColor,
    color_rgba* pTrialMaxColor,
    const vec4F* pXl,
    const vec4F* pXh,
    std::uint32_t iscale
) {
    if (mode == 1) {
        // fix degenerate case where the input collapses to a single colorspace voxel, and we loose all freedom (test
        // with grayscale ramps)
        for (std::uint32_t i = 0; i < 3; i++) {
            if (pTrialMinColor->m_c[i] == pTrialMaxColor->m_c[i]) {
                if (fabs(pXl->m_c[i] - pXh->m_c[i]) > 0.0f) {
                    if (pTrialMinColor->m_c[i] > (iscale >> 1)) {
                        if (pTrialMinColor->m_c[i] > 0) {
                            pTrialMinColor->m_c[i]--;
                        } else if (pTrialMaxColor->m_c[i] < iscale) {
                            pTrialMaxColor->m_c[i]++;
                        }
                    } else {
                        if (pTrialMaxColor->m_c[i] < iscale) {
                            pTrialMaxColor->m_c[i]++;
                        } else if (pTrialMinColor->m_c[i] > 0) {
                            pTrialMinColor->m_c[i]--;
                        }
                    }
                }
            }
        }
    }
}

static std::uint64_t find_optimal_solution(
    std::uint32_t mode,
    vec4F xl,
    vec4F xh,
    const color_cell_compressor_params* pParams,
    color_cell_compressor_results* pResults
) {
    vec4F_saturate_in_place(&xl);
    vec4F_saturate_in_place(&xh);

    if (pParams->m_has_pbits) {
        const std::int32_t iscalep = (1 << (pParams->m_comp_bits + 1)) - 1;
        const float scalep = (float)iscalep;

        const std::int32_t totalComps = pParams->m_has_alpha ? 4 : 3;

        std::uint32_t best_pbits[2];
        color_rgba bestMinColor, bestMaxColor;

        if (!pParams->m_endpoints_share_pbit) {
            float best_err0 = 1e+9;
            float best_err1 = 1e+9;

            for (std::int32_t p = 0; p < 2; p++) {
                color_rgba xMinColor, xMaxColor;

                // Notes: The pbit controls which quantization intervals are selected.
                // total_levels=2^(comp_bits+1), where comp_bits=4 for mode 0, etc.
                // pbit 0: v=(b*2)/(total_levels-1), pbit 1: v=(b*2+1)/(total_levels-1) where b is the component bin
                // from [0,total_levels/2-1] and v is the [0,1] component value rearranging you get for pbit 0:
                // b=floor(v*(total_levels-1)/2+.5) rearranging you get for pbit 1: b=floor((v*(total_levels-1)-1)/2+.5)
                if (pParams->m_comp_bits == 5) {
                    for (std::uint32_t c = 0; c < 4; c++) {
                        std::int32_t vl = (std::int32_t)(xl.m_c[c] * 31.0f);
                        vl += (xl.m_c[c] > g_mode7_rgba_midpoints[vl][p]);
                        xMinColor.m_c[c] = (std::uint8_t)clampi(vl * 2 + p, p, 63 - 1 + p);

                        std::int32_t vh = (std::int32_t)(xh.m_c[c] * 31.0f);
                        vh += (xh.m_c[c] > g_mode7_rgba_midpoints[vh][p]);
                        xMaxColor.m_c[c] = (std::uint8_t)clampi(vh * 2 + p, p, 63 - 1 + p);
                    }
                } else {
                    for (std::uint32_t c = 0; c < 4; c++) {
                        xMinColor.m_c[c] = (std::uint8_t)(clampi(
                            ((std::int32_t)((xl.m_c[c] * scalep - p) / 2.0f + .5f)) * 2 + p, p, iscalep - 1 + p
                        ));
                        xMaxColor.m_c[c] = (std::uint8_t)(clampi(
                            ((std::int32_t)((xh.m_c[c] * scalep - p) / 2.0f + .5f)) * 2 + p, p, iscalep - 1 + p
                        ));
                    }
                }

                color_rgba scaledLow = scale_color(&xMinColor, pParams);
                color_rgba scaledHigh = scale_color(&xMaxColor, pParams);

                float err0 = 0, err1 = 0;
                for (std::int32_t i = 0; i < totalComps; i++) {
                    err0 += squaref(scaledLow.m_c[i] - xl.m_c[i] * 255.0f);
                    err1 += squaref(scaledHigh.m_c[i] - xh.m_c[i] * 255.0f);
                }

                if (err0 < best_err0) {
                    best_err0 = err0;
                    best_pbits[0] = p;

                    bestMinColor.m_c[0] = xMinColor.m_c[0] >> 1;
                    bestMinColor.m_c[1] = xMinColor.m_c[1] >> 1;
                    bestMinColor.m_c[2] = xMinColor.m_c[2] >> 1;
                    bestMinColor.m_c[3] = xMinColor.m_c[3] >> 1;
                }

                if (err1 < best_err1) {
                    best_err1 = err1;
                    best_pbits[1] = p;

                    bestMaxColor.m_c[0] = xMaxColor.m_c[0] >> 1;
                    bestMaxColor.m_c[1] = xMaxColor.m_c[1] >> 1;
                    bestMaxColor.m_c[2] = xMaxColor.m_c[2] >> 1;
                    bestMaxColor.m_c[3] = xMaxColor.m_c[3] >> 1;
                }
            }
        } else {
            // Endpoints share a p-bit, and have 6 bits: mode 1.
            assert(pParams->m_comp_bits == 6);
            float best_err = 1e+9;

            for (std::int32_t p = 0; p < 2; p++) {
                color_rgba xMinColor, xMaxColor;
                for (std::uint32_t c = 0; c < 4; c++) {
                    std::int32_t vl = (std::int32_t)(xl.m_c[c] * 63.0f);
                    vl += (xl.m_c[c] > g_mode1_rgba_midpoints[vl][p]);
                    xMinColor.m_c[c] = (std::uint8_t)clampi(vl * 2 + p, p, 127 - 1 + p);

                    std::int32_t vh = (std::int32_t)(xh.m_c[c] * 63.0f);
                    vh += (xh.m_c[c] > g_mode1_rgba_midpoints[vh][p]);
                    xMaxColor.m_c[c] = (std::uint8_t)clampi(vh * 2 + p, p, 127 - 1 + p);
                }

                color_rgba scaledLow = scale_color(&xMinColor, pParams);
                color_rgba scaledHigh = scale_color(&xMaxColor, pParams);

                float err = 0;
                for (std::int32_t i = 0; i < totalComps; i++) {
                    err += squaref((scaledLow.m_c[i] / 255.0f) - xl.m_c[i])
                        + squaref((scaledHigh.m_c[i] / 255.0f) - xh.m_c[i]);
                }

                if (err < best_err) {
                    best_err = err;
                    best_pbits[0] = p;
                    best_pbits[1] = p;
                    for (std::uint32_t j = 0; j < 4; j++) {
                        bestMinColor.m_c[j] = xMinColor.m_c[j] >> 1;
                        bestMaxColor.m_c[j] = xMaxColor.m_c[j] >> 1;
                    }
                }
            }
        }

        fixDegenerateEndpoints(mode, &bestMinColor, &bestMaxColor, &xl, &xh, iscalep >> 1);

        if ((pResults->m_best_overall_err == UINT64_MAX)
            || color_quad_u8_notequals(&bestMinColor, &pResults->m_low_endpoint)
            || color_quad_u8_notequals(&bestMaxColor, &pResults->m_high_endpoint)
            || (best_pbits[0] != pResults->m_pbits[0]) || (best_pbits[1] != pResults->m_pbits[1])) {
            evaluate_solution(&bestMinColor, &bestMaxColor, best_pbits, pParams, pResults);
        }
    } else {
        assert(pParams->m_comp_bits == 7);

        color_rgba trialMinColor, trialMaxColor;
        for (std::uint32_t c = 0; c < 4; c++) {
            std::int32_t vl = (std::int32_t)(xl.m_c[c] * 127.0f);
            vl += (xl.m_c[c] > g_mode5_rgba_midpoints[vl]);
            trialMinColor.m_c[c] = (std::uint8_t)clampi(vl, 0, 127);

            std::int32_t vh = (std::int32_t)(xh.m_c[c] * 127.0f);
            vh += (xh.m_c[c] > g_mode5_rgba_midpoints[vh]);
            trialMaxColor.m_c[c] = (std::uint8_t)clampi(vh, 0, 127);
        }

        if ((pResults->m_best_overall_err == UINT64_MAX)
            || color_quad_u8_notequals(&trialMinColor, &pResults->m_low_endpoint)
            || color_quad_u8_notequals(&trialMaxColor, &pResults->m_high_endpoint)) {
            evaluate_solution(&trialMinColor, &trialMaxColor, pResults->m_pbits, pParams, pResults);
        }
    }

    return pResults->m_best_overall_err;
}

static std::uint64_t color_cell_compression(
    std::uint32_t mode,
    const color_cell_compressor_params* pParams,
    color_cell_compressor_results* pResults
) {
    assert((mode == 6) || (mode == 7) || (!pParams->m_has_alpha));

    pResults->m_best_overall_err = UINT64_MAX;

    // If the partition's colors are all the same in mode 1, then just pack them as a single color.
    if (mode == 1) {
        const std::uint32_t cr = pParams->m_pPixels[0].m_c[0], cg = pParams->m_pPixels[0].m_c[1],
                            cb = pParams->m_pPixels[0].m_c[2];

        bool allSame = true;
        for (std::uint32_t i = 1; i < pParams->m_num_pixels; i++) {
            if ((cr != pParams->m_pPixels[i].m_c[0]) || (cg != pParams->m_pPixels[i].m_c[1])
                || (cb != pParams->m_pPixels[i].m_c[2])) {
                allSame = false;
                break;
            }
        }

        if (allSame) {
            return pack_mode1_to_one_color(pParams, pResults, cr, cg, cb, pResults->m_pSelectors);
        }
    } else if (mode == 7) {
        const std::uint32_t cr = pParams->m_pPixels[0].m_c[0], cg = pParams->m_pPixels[0].m_c[1],
                            cb = pParams->m_pPixels[0].m_c[2], ca = pParams->m_pPixels[0].m_c[3];

        bool allSame = true;
        for (std::uint32_t i = 1; i < pParams->m_num_pixels; i++) {
            if ((cr != pParams->m_pPixels[i].m_c[0]) || (cg != pParams->m_pPixels[i].m_c[1])
                || (cb != pParams->m_pPixels[i].m_c[2]) || (ca != pParams->m_pPixels[i].m_c[3])) {
                allSame = false;
                break;
            }
        }

        if (allSame) {
            return pack_mode7_to_one_color(
                pParams, pResults, cr, cg, cb, ca, pResults->m_pSelectors, pParams->m_num_pixels, pParams->m_pPixels
            );
        }
    }

    // Compute partition's mean color and principle axis.
    // The cell's pixels as floats, a pixel a vector, and past the cell's last its first again, which moves no least or
    // greatest. A sum below is a lane and adds a pixel at a time, so it is the sum a walk a channel at a time made.
    __m128 colors[16];
    for (std::uint32_t i = 0; i < 16; i++) {
        std::int32_t pixel;
        memcpy(&pixel, &pParams->m_pPixels[(i < pParams->m_num_pixels) ? i : 0], sizeof(pixel));
        colors[i] = _mm_cvtepi32_ps(_mm_cvtepu8_epi32(_mm_cvtsi32_si128(pixel)));
    }

    vec4F meanColor, axis;
    __m128 colorSum = _mm_setzero_ps();
    for (std::uint32_t i = 0; i < pParams->m_num_pixels; i++) {
        colorSum = _mm_add_ps(colorSum, colors[i]);
    }
    _mm_storeu_ps(meanColor.m_c, colorSum);

    vec4F meanColorScaled = vec4F_mul(&meanColor, 1.0f / (float)(pParams->m_num_pixels));

    meanColor = vec4F_mul(&meanColor, 1.0f / (float)(pParams->m_num_pixels * 255.0f));
    vec4F_saturate_in_place(&meanColor);

    if (pParams->m_has_alpha) {
        // Use incremental PCA for RGBA PCA, because it's simple.
        vec4F_set_scalar(&axis, 0.0f);
        for (std::uint32_t i = 0; i < pParams->m_num_pixels; i++) {
            vec4F color = vec4F_from_color(&pParams->m_pPixels[i]);
            color = vec4F_sub(&color, &meanColorScaled);
            vec4F a = vec4F_mul(&color, color.m_c[0]);
            vec4F b = vec4F_mul(&color, color.m_c[1]);
            vec4F c = vec4F_mul(&color, color.m_c[2]);
            vec4F d = vec4F_mul(&color, color.m_c[3]);
            vec4F n = i ? axis : color;
            vec4F_normalize_in_place(&n);
            axis.m_c[0] += vec4F_dot(&a, &n);
            axis.m_c[1] += vec4F_dot(&b, &n);
            axis.m_c[2] += vec4F_dot(&c, &n);
            axis.m_c[3] += vec4F_dot(&d, &n);
        }
        vec4F_normalize_in_place(&axis);
    } else {
        // Use covar technique for RGB PCA, because it doesn't require per-pixel normalization.
        // r*r, r*g, r*b and g*g a lane each of the first sum, g*b and b*b of the second.
        __m128 cov0123 = _mm_setzero_ps(), cov45 = _mm_setzero_ps();
        const __m128 mean = _mm_loadu_ps(meanColorScaled.m_c);
        for (std::uint32_t i = 0; i < pParams->m_num_pixels; i++) {
            const __m128 d = _mm_sub_ps(colors[i], mean);
            cov0123 = _mm_add_ps(
                cov0123,
                _mm_mul_ps(_mm_shuffle_ps(d, d, _MM_SHUFFLE(1, 0, 0, 0)), _mm_shuffle_ps(d, d, _MM_SHUFFLE(1, 2, 1, 0)))
            );
            cov45 = _mm_add_ps(
                cov45,
                _mm_mul_ps(_mm_shuffle_ps(d, d, _MM_SHUFFLE(2, 2, 2, 1)), _mm_shuffle_ps(d, d, _MM_SHUFFLE(2, 2, 2, 2)))
            );
        }

        float cov[8];
        _mm_storeu_ps(cov, cov0123);
        _mm_storeu_ps(cov + 4, cov45);

        float vfr = .9f, vfg = 1.0f, vfb = .7f;
        for (std::uint32_t iter = 0; iter < 3; iter++) {
            float r = vfr * cov[0] + vfg * cov[1] + vfb * cov[2];
            float g = vfr * cov[1] + vfg * cov[3] + vfb * cov[4];
            float b = vfr * cov[2] + vfg * cov[4] + vfb * cov[5];

            float m = maximumf(maximumf(fabsf(r), fabsf(g)), fabsf(b));
            if (m > 1e-10f) {
                m = 1.0f / m;
                r *= m;
                g *= m;
                b *= m;
            }

            vfr = r;
            vfg = g;
            vfb = b;
        }

        float len = vfr * vfr + vfg * vfg + vfb * vfb;
        if (len < 1e-10f) {
            vec4F_set_scalar(&axis, 0.0f);
        } else {
            len = 1.0f / sqrtf(len);
            vfr *= len;
            vfg *= len;
            vfb *= len;
            vec4F_set(&axis, vfr, vfg, vfb, 0);
        }
    }

    // TODO: Try picking the 2 colors with the largest projection onto the axis, instead of computing new colors along
    // the axis.

    if (vec4F_dot(&axis, &axis) < .5f) {
        if (pParams->m_perceptual) {
            vec4F_set(&axis, .213f, .715f, .072f, pParams->m_has_alpha ? .715f : 0);
        } else {
            vec4F_set(&axis, 1.0f, 1.0f, 1.0f, pParams->m_has_alpha ? 1.0f : 0);
        }
        vec4F_normalize_in_place(&axis);
    }

    // Four pixels' projections at once, a channel's products added in a pixel's own order. The least and the greatest
    // are of the same numbers in another order, and so the same but for a zero's sign, which the mean it is added to
    // drops.
    float l, h;
    {
        const __m128 mean = _mm_loadu_ps(meanColorScaled.m_c);
        const __m128 axis0 = _mm_set1_ps(axis.m_c[0]), axis1 = _mm_set1_ps(axis.m_c[1]),
                     axis2 = _mm_set1_ps(axis.m_c[2]), axis3 = _mm_set1_ps(axis.m_c[3]);
        __m128 least = _mm_set1_ps(1e+9f), greatest = _mm_set1_ps(-1e+9f);
        for (std::uint32_t i = 0; i < pParams->m_num_pixels; i += 4) {
            __m128 q0 = _mm_sub_ps(colors[i], mean), q1 = _mm_sub_ps(colors[i + 1], mean),
                   q2 = _mm_sub_ps(colors[i + 2], mean), q3 = _mm_sub_ps(colors[i + 3], mean);
            _MM_TRANSPOSE4_PS(q0, q1, q2, q3);
            const __m128 d = _mm_add_ps(
                _mm_add_ps(_mm_add_ps(_mm_mul_ps(q0, axis0), _mm_mul_ps(q1, axis1)), _mm_mul_ps(q2, axis2)),
                _mm_mul_ps(q3, axis3)
            );
            least = _mm_min_ps(least, d);
            greatest = _mm_max_ps(greatest, d);
        }
        least = _mm_min_ps(least, _mm_movehl_ps(least, least));
        greatest = _mm_max_ps(greatest, _mm_movehl_ps(greatest, greatest));
        l = _mm_cvtss_f32(_mm_min_ss(least, _mm_shuffle_ps(least, least, 1)));
        h = _mm_cvtss_f32(_mm_max_ss(greatest, _mm_shuffle_ps(greatest, greatest, 1)));
    }

    l *= (1.0f / 255.0f);
    h *= (1.0f / 255.0f);

    vec4F b0 = vec4F_mul(&axis, l);
    vec4F b1 = vec4F_mul(&axis, h);
    vec4F c0 = vec4F_add(&meanColor, &b0);
    vec4F c1 = vec4F_add(&meanColor, &b1);
    vec4F minColor = vec4F_saturate(&c0);
    vec4F maxColor = vec4F_saturate(&c1);

    vec4F whiteVec;
    vec4F_set_scalar(&whiteVec, 1.0f);

    if (vec4F_dot(&minColor, &whiteVec) > vec4F_dot(&maxColor, &whiteVec)) {
        std::swap(minColor.m_c, maxColor.m_c);
    }

    // First find a solution using the block's PCA.
    if (!find_optimal_solution(mode, minColor, maxColor, pParams, pResults)) {
        return 0;
    }

    // Now try to refine the solution using least squares by computing the optimal endpoints from the current selectors.
    vec4F xl, xh;
    vec4F_set_scalar(&xl, 0.0f);
    vec4F_set_scalar(&xh, 0.0f);
    if (pParams->m_has_alpha) {
        compute_least_squares_endpoints_rgba(
            pParams->m_num_pixels, pResults->m_pSelectors, pParams->m_pSelector_weightsx, &xl, &xh, pParams->m_pPixels
        );
    } else {
        compute_least_squares_endpoints_rgb(
            pParams->m_num_pixels, pResults->m_pSelectors, pParams->m_pSelector_weightsx, &xl, &xh, pParams->m_pPixels,
            colors
        );
    }

    xl = vec4F_mul(&xl, (1.0f / 255.0f));
    xh = vec4F_mul(&xh, (1.0f / 255.0f));

    if (!find_optimal_solution(mode, xl, xh, pParams, pResults)) {
        return 0;
    }

    if (mode == 1) {
        // Try encoding the partition as a single color by using the optimal singe colors tables to encode the block to
        // its mean.
        color_cell_compressor_results avg_results = *pResults;
        const std::uint32_t r = (std::int32_t)(.5f + meanColor.m_c[0] * 255.0f),
                            g = (std::int32_t)(.5f + meanColor.m_c[1] * 255.0f),
                            b = (std::int32_t)(.5f + meanColor.m_c[2] * 255.0f);
        std::uint64_t avg_err = pack_mode1_to_one_color(pParams, &avg_results, r, g, b, pResults->m_pSelectors_temp);
        if (avg_err < pResults->m_best_overall_err) {
            *pResults = avg_results;
            memcpy(
                pResults->m_pSelectors, pResults->m_pSelectors_temp,
                sizeof(pResults->m_pSelectors[0]) * pParams->m_num_pixels
            );
            pResults->m_best_overall_err = avg_err;
        }
    } else if (mode == 7) {
        // Try encoding the partition as a single color by using the optimal singe colors tables to encode the block to
        // its mean.
        color_cell_compressor_results avg_results = *pResults;
        const std::uint32_t r = (std::int32_t)(.5f + meanColor.m_c[0] * 255.0f),
                            g = (std::int32_t)(.5f + meanColor.m_c[1] * 255.0f),
                            b = (std::int32_t)(.5f + meanColor.m_c[2] * 255.0f),
                            a = (std::int32_t)(.5f + meanColor.m_c[3] * 255.0f);
        std::uint64_t avg_err = pack_mode7_to_one_color(
            pParams, &avg_results, r, g, b, a, pResults->m_pSelectors_temp, pParams->m_num_pixels, pParams->m_pPixels
        );
        if (avg_err < pResults->m_best_overall_err) {
            *pResults = avg_results;
            memcpy(
                pResults->m_pSelectors, pResults->m_pSelectors_temp,
                sizeof(pResults->m_pSelectors[0]) * pParams->m_num_pixels
            );
            pResults->m_best_overall_err = avg_err;
        }
    }

    return pResults->m_best_overall_err;
}

// A block's sixteen pixels as estimate_partition weighs them under every partition: four pixels a vector, and for an
// error in YCbCr each pixel's luma and its two chroma differences, which no partition changes.
struct partition_block {
    __m128i m_pixels[4];
    ycbcr m_ycbcr[4];
};

// The estimate of one partition of two subsets, for mode 1 or 7: each subset's endpoints the corners of its pixels'
// bounds, its palette between them, a pixel's selector the one its projection on the bounds' diagonal falls to, and
// its error to that palette entry, summed over the block. Both subsets and all sixteen pixels at once.
static std::uint64_t estimate_partition_error(
    const partition_block* pBlock,
    std::uint32_t partition,
    std::uint32_t mode,
    bool perceptual,
    const std::uint32_t pweights[4]
) {
    const bool has_alpha = (mode == 7);
    const std::uint32_t N = has_alpha ? 4 : 8;
    const weight_pairs* pPairs = has_alpha ? &g_bc7_weight_pairs2 : &g_bc7_weight_pairs3;
    const __m128i pairs = _mm_load_si128((const __m128i*)pPairs->m_lo);
    const __m128i zero = _mm_setzero_si128();
    const __m128i ones = _mm_set1_epi32(-1);

    __m128i second[4];
    for (std::uint32_t k = 0; k < 4; k++) {
        second[k] = _mm_load_si128((const __m128i*)(g_bc7_partition2_lanes.m_second[partition] + k * 4));
    }

    // Each subset's bounds: the other subset's pixels stand at the far end of each, and so move neither.
    __m128i lo[2] = { ones, ones }, hi[2] = { zero, zero };
    for (std::uint32_t k = 0; k < 4; k++) {
        const __m128i px = pBlock->m_pixels[k];
        lo[0] = _mm_min_epu8(lo[0], _mm_or_si128(px, second[k]));
        hi[0] = _mm_max_epu8(hi[0], _mm_andnot_si128(second[k], px));
        lo[1] = _mm_min_epu8(lo[1], _mm_or_si128(px, _mm_xor_si128(second[k], ones)));
        hi[1] = _mm_max_epu8(hi[1], _mm_and_si128(px, second[k]));
    }

    // A subset's palette a channel, 16 bits an entry, its dots on the bounds' diagonal and the thresholds between
    // them. Mode 1 holds no alpha: its ends' are nought, as its weight is.
    const __m128i channels = _mm_cvtsi32_si128(has_alpha ? -1 : 0x00FFFFFF);
    const __m128i one = _mm_set1_epi32(1);
    __m128i palette[2][4];
    __m128i axis[2];
    alignas(16) std::int32_t thresh[2][8];
    for (std::uint32_t subset = 0; subset < 2; subset++) {
        __m128i l = lo[subset], h = hi[subset];
        l = _mm_min_epu8(l, _mm_srli_si128(l, 8));
        l = _mm_min_epu8(l, _mm_srli_si128(l, 4));
        h = _mm_max_epu8(h, _mm_srli_si128(h, 8));
        h = _mm_max_epu8(h, _mm_srli_si128(h, 4));
        l = _mm_and_si128(l, channels);
        h = _mm_and_si128(h, channels);

        // A channel's two ends a pair of bytes, as maddubs weighs them, the pair in every lane.
        const __m128i ends = _mm_unpacklo_epi8(l, h);
        palette[subset][0] = palette_of(_mm_shuffle_epi8(ends, _mm_set1_epi16(0x0100)), pairs);
        palette[subset][1] = palette_of(_mm_shuffle_epi8(ends, _mm_set1_epi16(0x0302)), pairs);
        palette[subset][2] = palette_of(_mm_shuffle_epi8(ends, _mm_set1_epi16(0x0504)), pairs);
        palette[subset][3] = palette_of(_mm_shuffle_epi8(ends, _mm_set1_epi16(0x0706)), pairs);

        const __m128i step = _mm_sub_epi16(_mm_cvtepu8_epi16(h), _mm_cvtepu8_epi16(l));
        axis[subset] = _mm_unpacklo_epi64(step, step);
        const __m128i step_rg = _mm_shuffle_epi32(step, _MM_SHUFFLE(0, 0, 0, 0)),
                      step_ba = _mm_shuffle_epi32(step, _MM_SHUFFLE(1, 1, 1, 1));
        const __m128i dots_lo = _mm_add_epi32(
            _mm_madd_epi16(_mm_unpacklo_epi16(palette[subset][0], palette[subset][1]), step_rg),
            _mm_madd_epi16(_mm_unpacklo_epi16(palette[subset][2], palette[subset][3]), step_ba)
        );
        const __m128i dots_hi = _mm_add_epi32(
            _mm_madd_epi16(_mm_unpackhi_epi16(palette[subset][0], palette[subset][1]), step_rg),
            _mm_madd_epi16(_mm_unpackhi_epi16(palette[subset][2], palette[subset][3]), step_ba)
        );
        _mm_store_si128(
            (__m128i*)thresh[subset],
            _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(dots_lo, _mm_alignr_epi8(dots_hi, dots_lo, 4)), one), 1)
        );
        _mm_store_si128(
            (__m128i*)(thresh[subset] + 4),
            _mm_srai_epi32(_mm_add_epi32(_mm_add_epi32(dots_hi, _mm_srli_si128(dots_hi, 4)), one), 1)
        );
    }

    // A threshold in every lane, the first subset's and what the second's stands over it.
    __m128i threshold[7], over[7];
    for (std::uint32_t t = 0; t < N - 1; t++) {
        threshold[t] = _mm_set1_epi32(thresh[0][t]);
        over[t] = _mm_set1_epi32(thresh[1][t] - thresh[0][t]);
    }

    // A pixel's selector: the thresholds of its own subset its projection stands at or over, the dots rising
    // with the palette, so the count is the walk down from the last threshold.
    __m128i sels[4];
    for (std::uint32_t k = 0; k < 4; k++) {
        const __m128i px = pBlock->m_pixels[k];
        const __m128i axis_lo = _mm_blendv_epi8(axis[0], axis[1], _mm_unpacklo_epi32(second[k], second[k]));
        const __m128i axis_hi = _mm_blendv_epi8(axis[0], axis[1], _mm_unpackhi_epi32(second[k], second[k]));
        const __m128i d = _mm_hadd_epi32(
            _mm_madd_epi16(_mm_cvtepu8_epi16(px), axis_lo), _mm_madd_epi16(_mm_unpackhi_epi8(px, zero), axis_hi)
        );
        __m128i sel = _mm_set1_epi32((std::int32_t)N - 1);
        for (std::uint32_t t = 0; t < N - 1; t++) {
            sel = _mm_add_epi32(
                sel, _mm_cmpgt_epi32(_mm_add_epi32(threshold[t], _mm_and_si128(over[t], second[k])), d)
            );
        }
        sels[k] = sel;
    }

    // The palette entry each pixel chose, as the pixels lie: a channel's two palettes one table, a subset's half
    // of it picked by the selector's fourth bit.
    const __m128i in_second
        = _mm_packs_epi16(_mm_packs_epi32(second[0], second[1]), _mm_packs_epi32(second[2], second[3]));
    const __m128i chosen = _mm_or_si128(
        _mm_packus_epi16(_mm_packs_epi32(sels[0], sels[1]), _mm_packs_epi32(sels[2], sels[3])),
        _mm_and_si128(in_second, _mm_set1_epi8(8))
    );
    __m128i colors[4];
    interleave_rgba(
        _mm_shuffle_epi8(_mm_packus_epi16(palette[0][0], palette[1][0]), chosen),
        _mm_shuffle_epi8(_mm_packus_epi16(palette[0][1], palette[1][1]), chosen),
        _mm_shuffle_epi8(_mm_packus_epi16(palette[0][2], palette[1][2]), chosen),
        _mm_shuffle_epi8(_mm_packus_epi16(palette[0][3], palette[1][3]), chosen), colors
    );

    // A pixel's error stands in 31 bits, the weights being what bc7enc_compress_block gives, and a pair of
    // them in 32: the sums are of pairs, in 64.
    const std::uint32_t alpha_weight = has_alpha ? pweights[3] : 0;
    __m128i sum = zero;
    for (std::uint32_t k = 0; k < 4; k++) {
        const __m128i px = pBlock->m_pixels[k];
        __m128i err;
        if (perceptual) {
            const ycbcr color = ycbcr_of(colors[k]);
            const __m128i dl = _mm_srai_epi32(_mm_sub_epi32(color.m_l, pBlock->m_ycbcr[k].m_l), 8);
            const __m128i dcr = _mm_srai_epi32(_mm_sub_epi32(color.m_cr, pBlock->m_ycbcr[k].m_cr), 8);
            const __m128i dcb = _mm_srai_epi32(_mm_sub_epi32(color.m_cb, pBlock->m_ycbcr[k].m_cb), 8);
            const __m128i dca = _mm_sub_epi32(_mm_srli_epi32(px, 24), _mm_srli_epi32(colors[k], 24));
            err = _mm_add_epi32(
                _mm_add_epi32(
                    _mm_mullo_epi32(square_epi32(dl), _mm_set1_epi32((std::int32_t)pweights[0])),
                    _mm_mullo_epi32(square_epi32(dcr), _mm_set1_epi32((std::int32_t)pweights[1]))
                ),
                _mm_add_epi32(
                    _mm_mullo_epi32(square_epi32(dcb), _mm_set1_epi32((std::int32_t)pweights[2])),
                    _mm_mullo_epi32(square_epi32(dca), _mm_set1_epi32((std::int32_t)alpha_weight))
                )
            );
        } else {
            err = weighted_distance(colors[k], px, distance_weights(pweights, has_alpha));
        }

        sum = _mm_add_epi64(sum, _mm_cvtepu32_epi64(_mm_hadd_epi32(err, err)));
    }

    return hsum_epi64(sum);
}

// This table contains bitmasks indicating which "key" partitions must be best ranked before this partition is worth
// evaluating. We first rank the best/most used 14 partitions (sorted by usefulness), record the best one found as the
// key partition, then use that to control the other partitions to evaluate. The quality loss is ~.08 dB RGB PSNR, the
// perf gain is up to ~11% (at uber level 0).
static const std::uint32_t g_partition_predictors[35] = { UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX,
    (1 << 1) | (1 << 2) | (1 << 8), (1 << 1) | (1 << 3) | (1 << 7), UINT32_MAX, UINT32_MAX,
    (1 << 2) | (1 << 8) | (1 << 16), (1 << 7) | (1 << 3) | (1 << 15), UINT32_MAX, (1 << 8) | (1 << 14) | (1 << 16),
    (1 << 7) | (1 << 14) | (1 << 15), UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, (1 << 14) | (1 << 15),
    (1 << 16) | (1 << 22) | (1 << 14), (1 << 17) | (1 << 24) | (1 << 14), (1 << 2) | (1 << 14) | (1 << 15) | (1 << 1),
    UINT32_MAX, (1 << 1) | (1 << 3) | (1 << 14) | (1 << 16) | (1 << 22), UINT32_MAX,
    (1 << 1) | (1 << 2) | (1 << 15) | (1 << 17) | (1 << 24), (1 << 1) | (1 << 3) | (1 << 22), UINT32_MAX, UINT32_MAX,
    UINT32_MAX, (1 << 14) | (1 << 15) | (1 << 16) | (1 << 17), UINT32_MAX, UINT32_MAX,
    (1 << 1) | (1 << 2) | (1 << 3) | (1 << 27) | (1 << 4) | (1 << 24),
    (1 << 14) | (1 << 15) | (1 << 16) | (1 << 11) | (1 << 17) | (1 << 27) };

// Estimate the partition used by modes 1/7. This scans through each partition and computes an approximate error for
// each.
static std::uint32_t estimate_partition(
    const color_rgba* pPixels,
    bool perceptual,
    const std::uint32_t pweights[4],
    std::uint32_t mode
) {
    std::uint64_t best_err = UINT64_MAX;
    std::uint32_t best_partition = 0;

    partition_block block;
    for (std::uint32_t k = 0; k < 4; k++) {
        block.m_pixels[k] = _mm_loadu_si128((const __m128i*)(pPixels + k * 4));
        if (perceptual) {
            block.m_ycbcr[k] = ycbcr_of(block.m_pixels[k]);
        }
    }

    // Partition order sorted by usage frequency across a large test corpus. Pattern 34 (checkerboard) must appear in
    // slot 34.
    static const std::uint8_t s_sorted_partition_order[64]
        = { 1 - 1, 14 - 1, 2 - 1, 3 - 1, 16 - 1, 15 - 1, 11 - 1, 17 - 1, 4 - 1, 24 - 1, 27 - 1, 7 - 1, 8 - 1, 22 - 1,
              20 - 1, 30 - 1, 9 - 1, 5 - 1, 10 - 1, 21 - 1, 6 - 1, 32 - 1, 23 - 1, 18 - 1, 19 - 1, 12 - 1, 13 - 1,
              31 - 1, 25 - 1, 26 - 1, 29 - 1, 28 - 1, 33 - 1, 34 - 1, 35 - 1, 46 - 1, 47 - 1, 52 - 1, 50 - 1, 51 - 1,
              49 - 1, 39 - 1, 40 - 1, 38 - 1, 54 - 1, 53 - 1, 55 - 1, 37 - 1, 58 - 1, 59 - 1, 56 - 1, 42 - 1, 41 - 1,
              43 - 1, 44 - 1, 60 - 1, 45 - 1, 57 - 1, 48 - 1, 36 - 1, 61 - 1, 64 - 1, 63 - 1, 62 - 1 };

    assert(s_sorted_partition_order[34] == 34);

    std::int32_t best_key_partition = 0;

    for (std::uint32_t partition_iter = 0; (partition_iter < 64) && (best_err > 0); partition_iter++) {
        const std::uint32_t partition = s_sorted_partition_order[partition_iter];

        // Check to see if we should bother evaluating this partition at all, depending on the best partition found from
        // the first 14.
        if ((partition_iter >= 14) && (partition_iter <= 34)) {
            const std::uint32_t best_key_partition_bitmask = 1 << (best_key_partition + 1);
            if ((g_partition_predictors[partition] & best_key_partition_bitmask) == 0) {
                if (partition_iter == 34) {
                    break;
                }

                continue;
            }
        }

        const std::uint64_t total_subset_err = estimate_partition_error(&block, partition, mode, perceptual, pweights);
        if (total_subset_err < best_err) {
            best_err = total_subset_err;
            best_partition = partition;
        }

        // If the checkerboard pattern doesn't get the highest ranking vs. the previous (lower frequency) patterns, then
        // just stop now because statistically the subsequent patterns won't do well either.
        if ((partition == 34) && (best_partition != 34)) {
            break;
        }

        if (partition_iter == 13) {
            best_key_partition = best_partition;
        }

    } // partition

    return best_partition;
}

// A block's 128 bits as two halves, the low first, which encode_bc7_block lays as the block's bytes: a field put at
// once and not a byte of it at a time, into halves a register can hold.
struct block_bits {
    std::uint64_t m_lo = 0;
    std::uint64_t m_hi = 0;
    std::uint32_t m_ofs = 0;

    inline void put(std::uint64_t val, std::uint32_t num_bits) {
        assert(num_bits <= 64);
        assert((num_bits == 64) || (val < (1ULL << num_bits)));
        assert(m_ofs + num_bits <= 128);
        if (!num_bits) {
            return;
        }

        if (m_ofs < 64) {
            m_lo |= val << m_ofs;
            if (m_ofs + num_bits > 64) {
                m_hi |= val >> (64 - m_ofs);
            }
        } else {
            m_hi |= val << (m_ofs - 64);
        }
        m_ofs += num_bits;
    }

    // Sixteen selectors of num_bits each, an anchor's a bit shorter, its top bit being clear: anchors holds a bit a
    // pixel, set where the pixel is a subset's anchor.
    inline void put_selectors(const std::uint8_t* pSelectors, std::uint32_t num_bits, std::uint32_t anchors) {
        std::uint64_t packed = 0;
        std::uint32_t packed_bits = 0;
        for (std::uint32_t idx = 0; idx < 16; idx++) {
            packed |= (std::uint64_t)pSelectors[idx] << packed_bits;
            packed_bits += num_bits - ((anchors >> idx) & 1);
        }
        put(packed, packed_bits);
    }
};

struct bc7_optimization_results {
    std::uint32_t m_mode;
    std::uint32_t m_partition;
    std::uint8_t m_selectors[16];
    std::uint8_t m_alpha_selectors[16]; // mode 5 alone
    color_rgba m_low[2];
    color_rgba m_high[2];
    std::uint32_t m_pbits[2][2];
};

// What a mode's bits are, of the four a block is written in.
struct mode_layout {
    std::uint32_t m_subsets;
    std::uint32_t m_color_bits;
    std::uint32_t m_alpha_bits;
    std::uint32_t m_pbits; // a subset
    std::uint32_t m_index_bits;
};

static mode_layout layout_of(std::uint32_t mode) {
    assert((mode == 1) || (mode == 5) || (mode == 6) || (mode == 7));
    switch (mode) {
        case 1:
            return { 2, 6, 0, 1, 3 };
        case 5:
            return { 1, 7, 8, 0, 2 };
        case 6:
            return { 1, 7, 7, 2, 4 };
        default:
            return { 2, 5, 5, 2, 2 };
    }
}

static void encode_bc7_block(void* pBlock, bc7_optimization_results results) {
    const std::uint32_t mode = results.m_mode;
    const mode_layout layout = layout_of(mode);
    const std::uint32_t most_index = (1 << layout.m_index_bits) - 1;
    const std::uint8_t* pPartition = (layout.m_subsets == 2) ? &g_bc7_partition2[results.m_partition * 16] : nullptr;

    // An anchor's selector has its top bit clear: where it has not, the subset's ends are swapped.
    std::uint32_t anchors = 0;
    for (std::uint32_t k = 0; k < layout.m_subsets; k++) {
        const std::uint32_t anchor_index = k ? g_bc7_table_anchor_index_second_subset[results.m_partition] : 0;
        anchors |= 1u << anchor_index;

        if (results.m_selectors[anchor_index] & ((most_index + 1) >> 1)) {
            for (std::uint32_t i = 0; i < 16; i++) {
                if (!pPartition || (pPartition[i] == k)) {
                    results.m_selectors[i] = (std::uint8_t)(most_index - results.m_selectors[i]);
                }
            }

            // Mode 5's alpha has selectors of its own.
            for (std::uint32_t c = 0; c < ((mode == 5) ? 3u : 4u); c++) {
                std::swap(results.m_low[k].m_c[c], results.m_high[k].m_c[c]);
            }
            if (layout.m_pbits == 2) {
                std::swap(results.m_pbits[k][0], results.m_pbits[k][1]);
            }
        }
    }
    if ((mode == 5) && (results.m_alpha_selectors[0] & 2)) {
        for (std::uint32_t i = 0; i < 16; i++) {
            results.m_alpha_selectors[i] = (std::uint8_t)(3 - results.m_alpha_selectors[i]);
        }
        std::swap(results.m_low[0].m_c[3], results.m_high[0].m_c[3]);
    }

    block_bits bits;
    bits.put(1ull << mode, mode + 1);
    if (mode == 5) {
        bits.put(0, 2); // no rotation
    }
    if (pPartition) {
        bits.put(results.m_partition, 6);
    }

    for (std::uint32_t comp = 0; comp < 4; comp++) {
        const std::uint32_t comp_bits = (comp == 3) ? layout.m_alpha_bits : layout.m_color_bits;
        if (!comp_bits) {
            continue;
        }
        for (std::uint32_t subset = 0; subset < layout.m_subsets; subset++) {
            bits.put(results.m_low[subset].m_c[comp], comp_bits);
            bits.put(results.m_high[subset].m_c[comp], comp_bits);
        }
    }

    for (std::uint32_t subset = 0; subset < layout.m_subsets; subset++) {
        for (std::uint32_t p = 0; p < layout.m_pbits; p++) {
            bits.put(results.m_pbits[subset][p], 1);
        }
    }

    bits.put_selectors(results.m_selectors, layout.m_index_bits, anchors);
    if (mode == 5) {
        bits.put_selectors(results.m_alpha_selectors, layout.m_index_bits, anchors);
    }

    assert(bits.m_ofs == 128);

    // The halves' bytes are the block's where the low byte is first, as on every processor the vector code above runs
    // on.
    const std::uint64_t halves[2] = { bits.m_lo, bits.m_hi };
    memcpy(pBlock, halves, sizeof(halves));
}

// An error as a float holds it, 24 bits of it, which is what decides between modes: two that round to one are a tie,
// and the mode tried first keeps the block.
static inline std::uint64_t as_float_holds(std::uint64_t err) {
    return (std::uint64_t)((float)err + .5f);
}

static void handle_alpha_block_mode5(
    const color_rgba* pPixels,
    color_cell_compressor_params* pParams,
    std::uint32_t lo_a,
    std::uint32_t hi_a,
    bc7_optimization_results* pOpt_results5,
    std::uint64_t* pMode5_err,
    std::uint64_t* pMode5_alpha_err
) {
    pParams->m_pSelector_weightsx = (const vec4F*)g_bc7_weights2x;
    pParams->m_num_selector_weights = 4;

    pParams->m_comp_bits = 7;
    pParams->m_has_pbits = false;
    pParams->m_endpoints_share_pbit = false;
    pParams->m_has_alpha = false;

    pParams->m_num_pixels = 16;
    pParams->m_pPixels = pPixels;

    color_cell_compressor_results results5;
    results5.m_pSelectors = pOpt_results5->m_selectors;

    std::uint8_t selectors_temp[16];
    results5.m_pSelectors_temp = selectors_temp;

    *pMode5_err = color_cell_compression(5, pParams, &results5);
    assert(*pMode5_err == results5.m_best_overall_err);

    pOpt_results5->m_low[0] = results5.m_low_endpoint;
    pOpt_results5->m_high[0] = results5.m_high_endpoint;

    if (lo_a == hi_a) {
        *pMode5_alpha_err = 0;
        pOpt_results5->m_low[0].m_c[3] = (std::uint8_t)lo_a;
        pOpt_results5->m_high[0].m_c[3] = (std::uint8_t)hi_a;
        memset(pOpt_results5->m_alpha_selectors, 0, sizeof(pOpt_results5->m_alpha_selectors));
    } else {
        *pMode5_alpha_err = UINT64_MAX;

        const __m128i alphas = _mm_packus_epi16(
            _mm_packs_epi32(
                _mm_srli_epi32(_mm_loadu_si128((const __m128i*)(pParams->m_pPixels)), 24),
                _mm_srli_epi32(_mm_loadu_si128((const __m128i*)(pParams->m_pPixels + 4)), 24)
            ),
            _mm_packs_epi32(
                _mm_srli_epi32(_mm_loadu_si128((const __m128i*)(pParams->m_pPixels + 8)), 24),
                _mm_srli_epi32(_mm_loadu_si128((const __m128i*)(pParams->m_pPixels + 12)), 24)
            )
        );

        for (std::uint32_t pass = 0; pass < 2; pass++) {
            std::int32_t vals[4];
            vals[0] = lo_a;
            vals[3] = hi_a;

            const std::int32_t w_s1 = 21, w_s2 = 43;
            vals[1] = (vals[0] * (64 - w_s1) + vals[3] * w_s1 + 32) >> 6;
            vals[2] = (vals[0] * (64 - w_s2) + vals[3] * w_s2 + 32) >> 6;

            // Sixteen alphas at once: the nearest of the four values, the first of them on a tie.
            __m128i nearest = _mm_setzero_si128();
            __m128i be = _mm_set1_epi8((char)vals[0]);
            be = _mm_or_si128(_mm_subs_epu8(alphas, be), _mm_subs_epu8(be, alphas));
            for (std::int32_t s = 1; s < 4; s++) {
                const __m128i val = _mm_set1_epi8((char)vals[s]);
                const __m128i e = _mm_or_si128(_mm_subs_epu8(alphas, val), _mm_subs_epu8(val, alphas));
                const __m128i nearer = _mm_andnot_si128(_mm_cmpeq_epi8(e, be), _mm_cmpeq_epi8(_mm_min_epu8(e, be), e));
                nearest = _mm_blendv_epi8(nearest, _mm_set1_epi8((char)s), nearer);
                be = _mm_min_epu8(be, e);
            }

            std::uint8_t trial_alpha_selectors[16];
            _mm_storeu_si128((__m128i*)trial_alpha_selectors, nearest);

            const __m128i be_lo = _mm_cvtepu8_epi16(be);
            const __m128i be_hi = _mm_unpackhi_epi8(be, _mm_setzero_si128());
            const std::uint64_t trial_alpha_err
                = (std::uint64_t)hsum_epi32(_mm_add_epi32(_mm_madd_epi16(be_lo, be_lo), _mm_madd_epi16(be_hi, be_hi)))
                * pParams->m_weights[3];

            if (trial_alpha_err < *pMode5_alpha_err) {
                *pMode5_alpha_err = trial_alpha_err;
                pOpt_results5->m_low[0].m_c[3] = (std::uint8_t)lo_a;
                pOpt_results5->m_high[0].m_c[3] = (std::uint8_t)hi_a;
                memcpy(
                    pOpt_results5->m_alpha_selectors, trial_alpha_selectors, sizeof(pOpt_results5->m_alpha_selectors)
                );
            }

            if (pass == 0) {
                float xl, xh;
                compute_least_squares_endpoints_a(
                    16, trial_alpha_selectors, (const vec4F*)g_bc7_weights2x, &xl, &xh, pParams->m_pPixels
                );

                std::uint32_t new_lo_a = clampi((std::int32_t)floor(xl + .5f), 0, 255);
                std::uint32_t new_hi_a = clampi((std::int32_t)floor(xh + .5f), 0, 255);
                if (new_lo_a > new_hi_a) {
                    swapu(&new_lo_a, &new_hi_a);
                }

                if ((new_lo_a == lo_a) && (new_hi_a == hi_a)) {
                    break;
                }

                lo_a = new_lo_a;
                hi_a = new_hi_a;
            }
        }

        *pMode5_err += *pMode5_alpha_err;
    }
}

static void handle_alpha_block(
    void* pBlock,
    const color_rgba* pPixels,
    std::uint32_t mode_mask,
    color_cell_compressor_params* pParams
) {
    assert(mode_mask & ((1 << 5) | (1 << 6) | (1 << 7)));

    pParams->m_pSelector_weightsx = (const vec4F*)g_bc7_weights4x;
    pParams->m_num_selector_weights = 16;
    pParams->m_comp_bits = 7;
    pParams->m_has_pbits = true;
    pParams->m_endpoints_share_pbit = false;
    pParams->m_has_alpha = true;
    pParams->m_num_pixels = 16;
    pParams->m_pPixels = pPixels;

    bc7_optimization_results opt_results6, opt_results5, opt_results7;
    color_cell_compressor_results results6;
    memset(&results6, 0, sizeof(results6));

    std::uint64_t best_err = UINT64_MAX;
    std::uint32_t best_mode = 0;
    std::uint8_t selectors_temp[16];

    if (mode_mask & (1 << 6)) {
        results6.m_pSelectors = opt_results6.m_selectors;
        results6.m_pSelectors_temp = selectors_temp;

        best_err = as_float_holds(color_cell_compression(6, pParams, &results6));
        best_mode = 6;
    }

    if ((best_err > 0) && (mode_mask & (1 << 5))) {
        std::uint32_t lo_a = 255, hi_a = 0;
        for (std::uint32_t i = 0; i < 16; i++) {
            std::uint32_t a = pPixels[i].m_c[3];
            lo_a = minimumu(lo_a, a);
            hi_a = maximumu(hi_a, a);
        }

        std::uint64_t mode5_err, mode5_alpha_err;
        handle_alpha_block_mode5(pPixels, pParams, lo_a, hi_a, &opt_results5, &mode5_err, &mode5_alpha_err);

        mode5_err = as_float_holds(mode5_err);

        if (mode5_err < best_err) {
            best_err = mode5_err;
            best_mode = 5;
        }
    }

    if ((best_err > 0) && (mode_mask & (1 << 7))) {
        const std::uint32_t trial_partition = estimate_partition(pPixels, pParams->m_perceptual, pParams->m_weights, 7);

        pParams->m_pSelector_weightsx = (const vec4F*)g_bc7_weights2x;
        pParams->m_num_selector_weights = 4;
        pParams->m_comp_bits = 5;
        pParams->m_has_pbits = true;
        pParams->m_endpoints_share_pbit = false;
        pParams->m_has_alpha = true;

        const std::uint8_t* pPartition = &g_bc7_partition2[trial_partition * 16];

        color_rgba subset_colors[2][16];

        std::uint32_t subset_total_colors7[2] = { 0, 0 };

        std::uint8_t subset_pixel_index7[2][16];
        std::uint8_t subset_selectors7[2][16];
        color_cell_compressor_results subset_results7[2];

        for (std::uint32_t idx = 0; idx < 16; idx++) {
            const std::uint32_t p = pPartition[idx];
            subset_colors[p][subset_total_colors7[p]] = pPixels[idx];
            subset_pixel_index7[p][subset_total_colors7[p]] = (std::uint8_t)idx;
            subset_total_colors7[p]++;
        }

        std::uint64_t trial_err = 0;
        for (std::uint32_t subset = 0; subset < 2; subset++) {
            pParams->m_num_pixels = subset_total_colors7[subset];
            pParams->m_pPixels = &subset_colors[subset][0];

            color_cell_compressor_results* pResults = &subset_results7[subset];
            pResults->m_pSelectors = &subset_selectors7[subset][0];
            pResults->m_pSelectors_temp = selectors_temp;
            std::uint64_t err = color_cell_compression(7, pParams, pResults);
            trial_err += err;
            if (as_float_holds(trial_err) > best_err) {
                break;
            }

        } // subset

        const std::uint64_t mode7_trial_err = as_float_holds(trial_err);

        if (mode7_trial_err < best_err) {
            best_err = mode7_trial_err;
            best_mode = 7;
            opt_results7.m_mode = 7;
            opt_results7.m_partition = trial_partition;
            for (std::uint32_t subset = 0; subset < 2; subset++) {
                for (std::uint32_t i = 0; i < subset_total_colors7[subset]; i++) {
                    opt_results7.m_selectors[subset_pixel_index7[subset][i]] = subset_selectors7[subset][i];
                }
                opt_results7.m_low[subset] = subset_results7[subset].m_low_endpoint;
                opt_results7.m_high[subset] = subset_results7[subset].m_high_endpoint;
                opt_results7.m_pbits[subset][0] = subset_results7[subset].m_pbits[0];
                opt_results7.m_pbits[subset][1] = subset_results7[subset].m_pbits[1];
            }
        }
    }

    if (best_mode == 7) {
        encode_bc7_block(pBlock, opt_results7);
    } else if (best_mode == 5) {
        opt_results5.m_mode = 5;
        opt_results5.m_partition = 0;

        encode_bc7_block(pBlock, opt_results5);
    } else if (best_mode == 6) {
        opt_results6.m_mode = 6;
        opt_results6.m_partition = 0;
        opt_results6.m_low[0] = results6.m_low_endpoint;
        opt_results6.m_high[0] = results6.m_high_endpoint;
        opt_results6.m_pbits[0][0] = results6.m_pbits[0];
        opt_results6.m_pbits[0][1] = results6.m_pbits[1];

        encode_bc7_block(pBlock, opt_results6);
    } else {
        assert(0);
    }
}

static void handle_opaque_block(
    void* pBlock,
    const color_rgba* pPixels,
    std::uint32_t mode_mask,
    color_cell_compressor_params* pParams
) {
    assert(mode_mask & ((1 << 1) | (1 << 6)));

    std::uint8_t selectors_temp[16];

    bc7_optimization_results opt_results;

    std::uint64_t best_err = UINT64_MAX;

    pParams->m_num_pixels = 16;
    pParams->m_pPixels = pPixels;
    pParams->m_has_alpha = false;

    opt_results.m_partition = 0;

    // Mode 6
    if (mode_mask & (1 << 6)) {
        pParams->m_pSelector_weightsx = (const vec4F*)g_bc7_weights4x;
        pParams->m_num_selector_weights = 16;
        pParams->m_comp_bits = 7;
        pParams->m_has_pbits = true;
        pParams->m_endpoints_share_pbit = false;

        color_cell_compressor_results results6;
        results6.m_pSelectors = opt_results.m_selectors;
        results6.m_pSelectors_temp = selectors_temp;

        best_err = as_float_holds(color_cell_compression(6, pParams, &results6));

        opt_results.m_mode = 6;
        opt_results.m_low[0] = results6.m_low_endpoint;
        opt_results.m_high[0] = results6.m_high_endpoint;
        opt_results.m_pbits[0][0] = results6.m_pbits[0];
        opt_results.m_pbits[0][1] = results6.m_pbits[1];
    }

    // Mode 1
    if ((best_err > 0) && (mode_mask & (1 << 1))) {
        const std::uint32_t trial_partition = estimate_partition(pPixels, pParams->m_perceptual, pParams->m_weights, 1);

        pParams->m_pSelector_weightsx = (const vec4F*)g_bc7_weights3x;
        pParams->m_num_selector_weights = 8;
        pParams->m_comp_bits = 6;
        pParams->m_has_pbits = true;
        pParams->m_endpoints_share_pbit = true;

        const std::uint8_t* pPartition = &g_bc7_partition2[trial_partition * 16];

        color_rgba subset_colors[2][16];

        std::uint32_t subset_total_colors1[2] = { 0, 0 };

        std::uint8_t subset_pixel_index1[2][16];
        std::uint8_t subset_selectors1[2][16];
        color_cell_compressor_results subset_results1[2];

        for (std::uint32_t idx = 0; idx < 16; idx++) {
            const std::uint32_t p = pPartition[idx];
            subset_colors[p][subset_total_colors1[p]] = pPixels[idx];
            subset_pixel_index1[p][subset_total_colors1[p]] = (std::uint8_t)idx;
            subset_total_colors1[p]++;
        }

        std::uint64_t trial_err = 0;
        for (std::uint32_t subset = 0; subset < 2; subset++) {
            pParams->m_num_pixels = subset_total_colors1[subset];
            pParams->m_pPixels = &subset_colors[subset][0];

            color_cell_compressor_results* pResults = &subset_results1[subset];
            pResults->m_pSelectors = &subset_selectors1[subset][0];
            pResults->m_pSelectors_temp = selectors_temp;
            std::uint64_t err = color_cell_compression(1, pParams, pResults);

            trial_err += err;
            if (as_float_holds(trial_err) > best_err) {
                break;
            }

        } // subset

        const std::uint64_t mode1_trial_err = as_float_holds(trial_err);
        if (mode1_trial_err < best_err) {
            best_err = mode1_trial_err;
            opt_results.m_mode = 1;
            opt_results.m_partition = trial_partition;
            for (std::uint32_t subset = 0; subset < 2; subset++) {
                for (std::uint32_t i = 0; i < subset_total_colors1[subset]; i++) {
                    opt_results.m_selectors[subset_pixel_index1[subset][i]] = subset_selectors1[subset][i];
                }
                opt_results.m_low[subset] = subset_results1[subset].m_low_endpoint;
                opt_results.m_high[subset] = subset_results1[subset].m_high_endpoint;
                opt_results.m_pbits[subset][0] = subset_results1[subset].m_pbits[0];
            }
        }
    }

    encode_bc7_block(pBlock, opt_results);
}

void bc7enc_compress_block(void* pBlock, const void* pPixelsRGBA, std::uint32_t mode_mask, bool perceptual) {
    assert(g_initialized);

    const color_rgba* pPixels = (const color_rgba*)(pPixelsRGBA);

    // 128, 64, 16 and 32 of luma, the two chromas and alpha, each times four and the chromas scaled to luma's range
    // (https://en.wikipedia.org/wiki/YCbCr#ITU-R_BT.709_conversion). A lane of the selector walks holds a weight of
    // 512, and 32 bits a pixel's weighted error.
    const float pr_weight = (.5f / (1.0f - .2126f)) * (.5f / (1.0f - .2126f));
    const float pb_weight = (.5f / (1.0f - .0722f)) * (.5f / (1.0f - .0722f));

    color_cell_compressor_params params;
    params.m_perceptual = perceptual;
    params.m_weights[0] = perceptual ? 128 * 4 : 1;
    params.m_weights[1] = perceptual ? (std::int32_t)(64 * 4.0f * pr_weight) : 1;
    params.m_weights[2] = perceptual ? (std::int32_t)(16 * 4.0f * pb_weight) : 1;
    params.m_weights[3] = perceptual ? 32 * 4 : 1;

    for (std::uint32_t i = 0; i < 16; i++) {
        if (pPixels[i].m_c[3] < 255) {
            handle_alpha_block(pBlock, pPixels, mode_mask, &params);
            return;
        }
    }
    handle_opaque_block(pBlock, pPixels, mode_mask, &params);
}

namespace Rtx {
void encodeBc7(
    const BlockTexels& texels,
    const Bc7Modes modes,
    const Bc7Error error,
    const std::span<std::byte, 16> into
) {
    static std::once_flag made;
    std::call_once(made, bc7enc_compress_block_init);
    const std::uint32_t mask = modes == Bc7Modes::Mode5Alone ? 1u << 5 : modes == Bc7Modes::Mode6Alone ? 1u << 6 : ~0u;
    bc7enc_compress_block(into.data(), texels.data(), mask, error == Bc7Error::LumaAndChroma);
}
} // namespace Rtx

/*
------------------------------------------------------------------------------
This software is available under 2 licenses -- choose whichever you prefer.
If you use this software in a product, attribution / credits is requested but not required.
------------------------------------------------------------------------------
ALTERNATIVE A - MIT License
Copyright(c) 2020-2021 Richard Geldreich, Jr.
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files(the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and / or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions :
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
------------------------------------------------------------------------------
ALTERNATIVE B - Public Domain(www.unlicense.org)
This is free and unencumbered software released into the public domain.
Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non - commercial, and by any means.
In jurisdictions that recognize copyright laws, the author or authors of this
software dedicate any and all copyright interest in the software to the public
domain.We make this dedication for the benefit of the public at large and to
the detriment of our heirs and successors.We intend this dedication to be an
overt act of relinquishment in perpetuity of all present and future rights to
this software under copyright law.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.IN NO EVENT SHALL THE
AUTHORS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
------------------------------------------------------------------------------
*/
