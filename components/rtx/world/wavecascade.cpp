#include "wavecascade.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

#include <osg/Vec2d>
#include <osg/Vec2f>

#include <components/misc/worldposition.hpp>
#include <components/rtx/shaders/scene.h>

#include "wavespectrum.hpp"

namespace Rtx
{
    namespace
    {
        /// Significant wave height over the surface's rms elevation: the oceanographers'
        /// definition, the mean of the highest third, which for a Gaussian sea is four standard
        /// deviations. What `SeaState` normalises its spectrum to, so that the one figure a person
        /// can picture is the one the sea is built from.
        constexpr float sSignificantOverRms = 4.0f;

        /// Two uniform numbers in `(0, 1)` from a grid index, and the same two every time, so a
        /// screenshot taken again draws the same water. Wang's integer hash.
        std::uint32_t scramble(std::uint32_t seed)
        {
            seed = (seed ^ 61u) ^ (seed >> 16u);
            seed *= 9u;
            seed = seed ^ (seed >> 4u);
            seed *= 0x27d4eb2du;
            return seed ^ (seed >> 15u);
        }

        /// A pair of standard normals, by Box-Muller off two hashes — what makes a spectrum a sea
        /// rather than a shape: an amplitude drawn at its expected value everywhere gives a surface
        /// whose every wave crests together.
        osg::Vec2f gaussians(std::uint32_t index)
        {
            // Away from zero on both, because the logarithm below is the one thing that cannot take
            // it. `scramble` reaches zero once in four thousand million and this costs nothing.
            const float first = (static_cast<float>(scramble(index) >> 8) + 0.5f) / 16777216.0f;
            const float second = (static_cast<float>(scramble(index ^ 0x9e3779b9u) >> 8) + 0.5f) / 16777216.0f;

            const float radius = std::sqrt(-2.0f * std::log(first));
            const float angle = Shaders::TAU * second;

            return osg::Vec2f(radius * std::cos(angle), radius * std::sin(angle));
        }

        /// How fast the dispersion relation carries a wavenumber into a frequency, `dw/dk` — the
        /// Jacobian that turns a spectrum over frequency into one over wavevectors, in closed form
        /// from `w^2 = g k tanh(k h)`.
        float groupSlope(const SeaState& sea, float wavenumber)
        {
            const float depth = wavenumber * sea.mDepth;
            const float tanh = std::tanh(depth);
            const float frequency = sea.getFrequency(wavenumber);

            return sGravity * (tanh + depth * (1.0f - tanh * tanh)) / (2.0f * frequency);
        }

        /// Donelan-Banner's density at an angle off the wind, normalised over the circle: a
        /// `sech^2` of the width `getSpread` states, over the `2 tanh(s pi) / s` it covers.
        float spreadAt(float spread, float angle)
        {
            const float shape = 1.0f / std::cosh(spread * angle);

            return spread * shape * shape / (2.0f * std::tanh(spread * Shaders::PI));
        }

        /// The wavevector entry `at` of `cascade` stands for, in radians a world unit: the one
        /// statement of which entry is which wave, for the draw, the curvature and the slope alike.
        /// In double, because the sums over it run to tens of thousands of terms.
        osg::Vec2d wavevectorAt(const WaveCascade& cascade, const std::size_t at)
        {
            const double step = double{ Shaders::TAU } / double{ cascade.mTile.mExtent };
            const std::int32_t half = static_cast<std::int32_t>(cascade.mTile.mGrid) / 2;
            const std::int32_t row = static_cast<std::int32_t>(at / cascade.mTile.mGrid) - half;
            const std::int32_t column = static_cast<std::int32_t>(at % cascade.mTile.mGrid) - half;

            return osg::Vec2d(step * column, step * row);
        }

        /// `(cos, sin)` of `TAU steps / WAVE_GRID`, for up to a quarter turn of steps, off whichever
        /// axis is nearer. So the axes are exact, where `cos` of a rounded `PI / 2` is not nought,
        /// and an entry and its mirror about the eighth are the same two numbers swapped.
        osg::Vec2d quarterPhasor(std::size_t steps)
        {
            constexpr std::size_t eighth = Shaders::WAVE_GRID / 8;
            const auto angleOf
                = [](std::size_t of) { return 2.0 * std::numbers::pi * static_cast<double>(of) / Shaders::WAVE_GRID; };

            if (steps <= eighth)
                return osg::Vec2d(std::cos(angleOf(steps)), std::sin(angleOf(steps)));

            const double rest = angleOf(2 * eighth - steps);
            return osg::Vec2d(std::sin(rest), std::cos(rest));
        }
    }

    std::array<WaveCascade, Shaders::WAVE_CASCADES> makeWaveCascades(const SeaState& sea)
    {
        std::array<WaveCascade, Shaders::WAVE_CASCADES> cascades{};

        // Summed across every tile, because the significant height describes the surface and each
        // tile is an independent draw of a share of it. In double, over tens of thousands of terms.
        double variance = 0.0;

        for (std::size_t index = 0; index < Shaders::WAVE_CASCADES; ++index)
        {
            WaveCascade& cascade = cascades[index];
            cascade.mTile = sWaveTiles[index];

            const std::size_t count = cascade.mTile.mGrid * cascade.mTile.mGrid;

            cascade.mAmplitudes.assign(count, osg::Vec2f());
            cascade.mTurnRates.assign(count, 0.0f);

            // What this tile can hold: a wave longer than its width is not periodic in it, and one
            // shorter than two of its texels is not there at all. Both tiles are wide enough and
            // fine enough for the whole spectrum, so what actually bounds the band is the spectrum's
            // own cutoff rather than either of these.
            const float longest = cascade.mTile.mExtent;
            const float shortest
                = std::max(sShortestWave, 2.0f * cascade.mTile.mExtent / static_cast<float>(cascade.mTile.mGrid));

            const float step = Shaders::TAU / cascade.mTile.mExtent;

            for (std::size_t at = 0; at < count; ++at)
            {
                const osg::Vec2f wavevector(wavevectorAt(cascade, at));

                const float wavenumber = wavevector.length();
                if (!(wavenumber > 0.0f))
                    continue;

                const float wavelength = Shaders::TAU / wavenumber;
                if (wavelength > longest || wavelength <= shortest)
                    continue;

                const float frequency = sea.getFrequency(wavenumber);

                // Spread about +X, the sea's own frame and never the wind's, because the wind
                // turns through a transition; the shader turns the tiles by `mSeaHeading` where
                // it samples them.
                const float angle = std::atan2(wavevector.y(), wavevector.x());

                // The spectrum over wavevectors: the density over frequency, carried across by
                // the dispersion relation's own slope, spread over directions, and divided by
                // the wavenumber because `d2k` is `k dk dtheta`.
                const float density = sea.getEnergy(frequency) * groupSlope(sea, wavenumber)
                    * spreadAt(sea.getSpread(frequency), std::remainder(angle, Shaders::TAU)) / wavenumber;

                // Half the density into each of the two Gaussians, which makes the pair a
                // circular complex normal, and a share of the density per tile, because
                // independent draws of a fraction of the variance sum to one draw of all of it.
                const float share = 1.0f / static_cast<float>(Shaders::WAVE_CASCADES);
                const float scale = std::sqrt(0.5f * share * density * step * step);

                // A whole stream apart per tile, because two tiles carrying the same draws are
                // one tile with the energy split.
                const std::uint32_t stream = static_cast<std::uint32_t>(index) * 0x51ed270bu;
                cascade.mAmplitudes[at] = gaussians(stream + static_cast<std::uint32_t>(at)) * scale;
                cascade.mTurnRates[at] = static_cast<float>(static_cast<double>(frequency) / (2.0 * std::numbers::pi));

                // Twice, because a wavevector and its opposite both carry it and the two draws
                // are independent — the convention `wavecolumns.comp` is written against.
                variance += 2.0 * double{ cascade.mAmplitudes[at].length2() };
            }
        }

        // Scaled to the height that was asked for: JONSWAP's `alpha` is a fetch-and-wind parameter
        // nothing here knows, and every term in it is a constant multiplier on everything above — so
        // it cancels, and the one number a person can picture takes its place.
        const float wanted = sea.mSignificantHeight / sSignificantOverRms;
        const float scale = variance > 0.0 ? static_cast<float>(double{ wanted } / std::sqrt(variance)) : 0.0f;

        for (WaveCascade& cascade : cascades)
            for (osg::Vec2f& amplitude : cascade.mAmplitudes)
                amplitude *= scale;

        return cascades;
    }

    WaveCurvature waveCurvature(const std::array<WaveCascade, Shaders::WAVE_CASCADES>& cascades)
    {
        // In double, for the reason `variance` is above, and stored as the floats the shader reads.
        double whole = 0.0;
        std::array<double, static_cast<std::size_t>(Shaders::WAVE_CASCADES) * Shaders::WAVE_LEVELS> resolved{};

        for (std::size_t index = 0; index < Shaders::WAVE_CASCADES; ++index)
        {
            const WaveCascade& cascade = cascades[index];
            const float texel = cascade.mTile.mExtent / static_cast<float>(cascade.mTile.mGrid);
            const float step = Shaders::TAU / cascade.mTile.mExtent;
            const std::int32_t half = static_cast<std::int32_t>(cascade.mTile.mGrid) / 2;

            // One power response per axis index per level, because the chain is separable; written
            // out rather than evaluated inside the sum, which would be five million sines a tile.
            // Two filters: Dirichlet's kernel for the level, and `(2 + cos(k w)) / 3` for the
            // bilinear tap that reads it — left out, this table would stand at nearly three times
            // what the shader reads in deep water.
            std::vector<float> power(Shaders::WAVE_LEVELS * cascade.mTile.mGrid);
            for (std::size_t level = 0; level < Shaders::WAVE_LEVELS; ++level)
            {
                const auto count = static_cast<float>(std::size_t{ 1 } << level);
                for (std::size_t along = 0; along < cascade.mTile.mGrid; ++along)
                {
                    const float phase
                        = 0.5f * step * static_cast<float>(static_cast<std::int32_t>(along) - half) * texel;
                    const float turn = std::sin(phase);
                    const float kernel = std::abs(turn) < 1e-6f ? 1.0f : std::sin(count * phase) / (count * turn);

                    power[level * cascade.mTile.mGrid + along]
                        = kernel * kernel * (2.0f + std::cos(2.0f * count * phase)) / 3.0f;
                }
            }

            for (std::size_t at = 0; at < cascade.mAmplitudes.size(); ++at)
            {
                const std::size_t row = at / cascade.mTile.mGrid;
                const std::size_t column = at % cascade.mTile.mGrid;

                const double squared = wavevectorAt(cascade, at).length2();
                const double weight = 2.0 * double{ cascade.mAmplitudes[at].length2() } * squared * squared;

                // The sea's own curvature, before any of the sampling above takes its share — so
                // that `WATER_CAUSTIC_FOLD` means the same thing whatever level a pixel reads.
                whole += weight;

                for (std::size_t level = 0; level < Shaders::WAVE_LEVELS; ++level)
                {
                    // Past this tile's own last level the chain has nothing further to average, and a
                    // sampler clamps — so the kernel does too, by reading the widest count the grid
                    // holds.
                    const std::size_t held = std::min(level, std::size_t{ cascade.mTile.levels() } - 1);

                    resolved[index * Shaders::WAVE_LEVELS + level] += weight
                        * double{ power[held * cascade.mTile.mGrid + column] }
                        * double{ power[held * cascade.mTile.mGrid + row] };
                }
            }
        }

        WaveCurvature carried;
        carried.mWhole = static_cast<float>(whole);
        if (whole > 0.0)
            for (std::size_t at = 0; at < resolved.size(); ++at)
                carried.mResolved[at] = static_cast<float>(resolved[at] / whole);

        return carried;
    }

    float waveSlope(const std::array<WaveCascade, Shaders::WAVE_CASCADES>& cascades)
    {
        double squared = 0.0;

        for (const WaveCascade& cascade : cascades)
            for (std::size_t at = 0; at < cascade.mAmplitudes.size(); ++at)
                squared += 2.0 * double{ cascade.mAmplitudes[at].length2() } * wavevectorAt(cascade, at).length2();

        return static_cast<float>(std::sqrt(squared));
    }

    std::array<osg::Vec2f, Shaders::WAVE_TWIDDLES> waveTwiddles()
    {
        constexpr std::size_t quarter = Shaders::WAVE_GRID / 4;

        std::array<osg::Vec2f, Shaders::WAVE_TWIDDLES> twiddles;
        for (std::size_t k = 0; k < twiddles.size(); ++k)
        {
            // Past a quarter turn is a quarter turn times `i`, which swaps and negates exactly.
            const osg::Vec2d near = quarterPhasor(k <= quarter ? k : k - quarter);
            const osg::Vec2d phasor = k <= quarter ? near : osg::Vec2d(-near.y(), near.x());
            twiddles[k] = osg::Vec2f(static_cast<float>(phasor.x()), static_cast<float>(phasor.y()));
        }
        return twiddles;
    }

    osg::Vec2f waveAnchor(const SceneOrigin& origin, const osg::Vec2f& heading, const float extent)
    {
        // `seaLocal`'s turn, in double.
        const Misc::WorldPosition from = origin.getWorld();
        const double hx = heading.x();
        const double hy = heading.y();
        const osg::Vec2d tiles(
            (hx * from.x() + hy * from.y()) / double{ extent }, (hx * from.y() - hy * from.x()) / double{ extent });
        return osg::Vec2f(partOfTile(tiles.x()), partOfTile(tiles.y()));
    }
}
