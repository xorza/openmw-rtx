#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_WAVETRANSFORM_H
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_WAVETRANSFORM_H

#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/portable.h>
#include <components/rtx/shaders/wave.h>

// The sea's transform on the device, `waverows.comp` and `wavecolumns.comp`: where each binds what it
// reads and writes, how wide its workgroups are, and what each dispatch is told. `wave.h` says what
// a tile is.

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// Where `waverows.comp` binds what it reads and writes in set 0, and how many there are. The
    /// shader's layout and the pass's own layout and writes are numbered by these and by nothing
    /// else, so the two cannot drift apart.
    const uint WAVE_ROWS_BIND_AMPLITUDES = 0;
    const uint WAVE_ROWS_BIND_TURN_RATES = 1;
    const uint WAVE_ROWS_BIND_FIELD = 2;

    /// Where `wavecolumns.comp` binds what it reads and writes in set 0, by the same rule.
    const uint WAVE_COLUMNS_BIND_FIELD = 0;
    const uint WAVE_COLUMNS_BIND_SURFACE = 1;
    const uint WAVE_COLUMNS_BIND_CURVATURE = 2;

    /// Where both passes bind the twiddles `wavelines.glsl` reads, past each one's own, and so how
    /// many each binds.
    const uint WAVE_BIND_TWIDDLES = 3;
    const uint WAVE_ROWS_BINDINGS = WAVE_BIND_TWIDDLES + 1;
    const uint WAVE_COLUMNS_BINDINGS = WAVE_BIND_TWIDDLES + 1;

    /// Threads in a transform workgroup, one per four points of the largest grid, which its passes take
    /// together (`transformLines`): 128 threads, and twelve kibibytes of shared memory for its three lines, under the
    /// sixteen Vulkan 1.4 promises.
    const uint WAVE_WORKGROUP = WAVE_GRID / 4u;

    /// What the row pass, which forms the spectra and transforms them along the rows, is told.
    ///
    /// **One thread a wavevector, and it forms all three pairs.** Every pair is the same `H(k, t)`
    /// times a different power of `ik`, so forming them together reads the amplitude once where
    /// three would read it three times.
    struct WaveRowsConstants
    {
        /// Points along each axis of this tile's grid.
        uint mCount;

        /// How many rows and columns either side of the grid's middle hold a wave, `Rtx::WaveTile::reach`: the
        /// dispatch runs over those rows alone, and the field holds no other.
        uint mReach;

        /// How wide the tile is in world units, which turns a grid index into a wavevector.
        float mExtent;

        /// How far the sea has run, in seconds, as two floats whose sum is the host's double —
        /// `Rtx::splitSeconds`, which `turnsAt` reduces exactly. The whole of what a frame changes.
        vec2 mTime;
    };

    /// What the column pass, which transforms the fields along the columns and unpacks them, is told.
    struct WaveColumnsConstants
    {
        /// Points along each axis of this tile's grid.
        uint mCount;

        /// The rows the field holds, `WaveRowsConstants::mReach` either side of the middle.
        uint mReach;
    };

#ifdef RTX_HOST
    // Pinned for the reason `scene.h` gives: the side that writes these bytes and the side that
    // reads them are different compilers.
    static_assert(sizeof(WaveRowsConstants) == 20, "WaveRowsConstants must be scalar-packed on every side");
    static_assert(sizeof(WaveColumnsConstants) == 8, "WaveColumnsConstants must be scalar-packed on every side");
}
#endif

#endif
