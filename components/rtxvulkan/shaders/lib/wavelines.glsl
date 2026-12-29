#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_WAVELINES_GLSL
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_LIB_WAVELINES_GLSL

// One line of each of the three packed fields, transformed together in shared memory: what `waverows.comp`
// and `wavecolumns.comp` both run, a workgroup a line.
//
// **Cooley-Tukey with the permutation done on the way in.** Stockham avoids the bit reversal by carrying an
// extra buffer through every stage; reversing an index is one instruction here and the load goes to shared
// memory anyway. Nine stages at the largest grid: one on the way in, two on the way out, and two a pass between
// them, each pass a barrier apart.
//
// **Three lines a workgroup and not one**, because every field of a row or a column is formed from, or
// composed into, the same cells: the row pass forms the three from one amplitude, and the column pass writes
// a texel out of all three.

#include "scene.h"
#include "shared/sets.h"
#include "shared/wavetransform.h"
#include "wave.h"

/// `exp(i TAU k / WAVE_GRID)` for each `k` below `WAVE_TWIDDLES`, from the host.
layout(set = SET_PASS, binding = WAVE_BIND_TWIDDLES, scalar) readonly buffer Twiddles
{
    vec2 twiddles[WAVE_TWIDDLES];
};

/// The three lines a workgroup transforms, before and after. Ping-pong is what Stockham buys and
/// this does not: one array a field, and a barrier between reading it and writing it.
shared vec2 gLines[3][WAVE_GRID];

/// Where the point `at` of a line `2^stages` long is put on the way in: its index with the low
/// `stages` bits reversed, which is what puts a decimation-in-time transform in order coming out.
/// `bitfieldReverse` turns the whole word, so the slot is the top `stages` bits of it.
uint reversedSlot(uint at, uint stages)
{
    return bitfieldReverse(at) >> (32u - stages);
}

/// Whether the row or column `at` of a grid of `count` stands within `reach` of its middle, where the spectrum is.
bool holdsWaves(uint at, uint count, uint reach)
{
    return at + reach - count / 2u <= 2u * reach;
}

/// Puts the points `at` and `at + count / 2` of `line` in place, `slot` the first's reversed: **the first stage's
/// butterfly, done on the way in**, whose two points are neighbours once reversed and whose twiddle is one.
void loadPair(int line, uint slot, vec2 lower, vec2 upper)
{
    gLines[line][slot] = lower + upper;
    gLines[line][slot + 1u] = lower - upper;
}

/// Four points of a line, two stages of the transform further on.
struct WaveQuad
{
    vec2 m0;
    vec2 m1;
    vec2 m2;
    vec2 m3;
};

/// The two stages whose butterflies are `span` and `2 span` long, over the four points of `line` from `base` on, each
/// `span` past the one before it.
///
/// **Positive, which is what makes this the inverse.** The forward transform turns the other way, and the sea's
/// amplitudes are stated as what an inverse turns into a surface.
///
/// @param first the twiddle of the shorter stage's two butterflies, and `second` of the longer's nearer one: its
///        farther one stands a quarter turn on, which swaps and negates exactly, as `Rtx::waveTwiddles` makes it.
WaveQuad transformedQuad(int line, uint base, uint span, vec2 first, vec2 second)
{
    const vec2 p0 = gLines[line][base];
    const vec2 p1 = turnedBy(gLines[line][base + span], first);
    const vec2 p2 = gLines[line][base + 2u * span];
    const vec2 p3 = turnedBy(gLines[line][base + 3u * span], first);

    const vec2 near = p0 + p1;
    const vec2 far = p0 - p1;
    const vec2 nearTurned = turnedBy(p2 + p3, second);
    const vec2 farTurned = turnedBy(p2 - p3, vec2(-second.y, second.x));

    return WaveQuad(near + nearTurned, far + farTurned, near - nearTurned, far - farTurned);
}

/// The twiddle a butterfly `span` long turns its point `within` by: `within / (2 span)` of a turn.
vec2 twiddleOf(uint within, uint span)
{
    return twiddles[within * (WAVE_GRID / (span << 1u))];
}

/// Transforms the three lines of `count` points in place, after a barrier that ends the load, **but for the first
/// stage, which the load did, and the last two, which the store does** (`transformedQuad` over `count / 4`): a tile's
/// stages are odd in number, so two at a time leave neither over. Every sum is the radix-2 transform's own, rounded
/// where it rounds; two stages a pass take half the trips through shared memory and half the barriers.
///
/// **The whole workgroup reaches every barrier**, which is why the idle threads of a narrow tile are turned
/// away inside the loop rather than before it: the largest grid sizes the workgroup and a smaller one
/// leaves most of it with nothing to do.
void transformLines(uint count)
{
    const uint thread = gl_LocalInvocationID.x;
    const bool works = thread < count / 4u;

    for (uint span = 2u; span < count / 4u; span <<= 2u)
    {
        if (works)
        {
            // Each thread owns one group of four a line: the points `span` apart inside a block of
            // `4 span`. The map is a partition, so no thread reads what another writes and one
            // barrier a pass is the whole of the ordering.
            const uint within = thread & (span - 1u);
            const uint base = ((thread - within) << 2u) + within;
            const vec2 first = twiddleOf(within, span);
            const vec2 second = twiddleOf(within, span << 1u);
            for (int line = 0; line < 3; ++line)
            {
                const WaveQuad quad = transformedQuad(line, base, span, first, second);
                gLines[line][base] = quad.m0;
                gLines[line][base + span] = quad.m1;
                gLines[line][base + 2u * span] = quad.m2;
                gLines[line][base + 3u * span] = quad.m3;
            }
        }

        barrier();
    }
}

#endif
