#include "fognoisemaker.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <osg/Vec3f>

#include <components/rtx/common/tableshapes.hpp>
#include <components/rtx/shaders/scene.h>

namespace Rtx
{
    namespace
    {
        constexpr std::int32_t sSize = static_cast<std::int32_t>(Shaders::FOG_FIELD_SIZE);
        constexpr std::int32_t sLevels = static_cast<std::int32_t>(Shaders::FOG_FIELD_LEVELS);

        constexpr std::int32_t sCells = static_cast<std::int32_t>(Shaders::FOG_FIELD_CELLS);

        std::int32_t sizeAt(std::int32_t level)
        {
            return static_cast<std::int32_t>(fogFieldSideAt(static_cast<std::uint32_t>(level)));
        }

        /// `v` taken modulo `period`, never negative.
        std::int32_t wrapped(std::int32_t v, std::int32_t period)
        {
            return ((v % period) + period) % period;
        }

        /// The eight corners around a point blended by its fractions, each corner's value asked of
        /// `at(dx, dy, dz)`.
        template <class Corner>
        float trilinear(const osg::Vec3f& fraction, const Corner& at)
        {
            float total = 0.0f;
            for (std::int32_t corner = 0; corner < 8; ++corner)
            {
                const std::int32_t dx = corner & 1;
                const std::int32_t dy = (corner >> 1) & 1;
                const std::int32_t dz = (corner >> 2) & 1;

                const float weight = (dx != 0 ? fraction.x() : 1.0f - fraction.x())
                    * (dy != 0 ? fraction.y() : 1.0f - fraction.y()) * (dz != 0 ? fraction.z() : 1.0f - fraction.z());
                total += at(dx, dy, dz) * weight;
            }

            return total;
        }

        /// A repeatable value in `[0, 1]` for a lattice point, with the point taken modulo `period`
        /// on all three axes, which is what makes the tile wrap without a seam.
        float valueAt(std::int32_t x, std::int32_t y, std::int32_t z, std::int32_t period, std::uint32_t seed)
        {
            const auto wrap = [period](std::int32_t v) { return static_cast<std::uint32_t>(wrapped(v, period)); };

            std::uint32_t h = wrap(x) * 1664525u + wrap(y) * 1013904223u + wrap(z) * 2654435761u + seed * 374761393u;
            h ^= h >> 15u;
            h *= 0x2c1b3c6du;
            h ^= h >> 12u;
            h *= 0x297a2d39u;
            h ^= h >> 15u;

            // Sixteen bits is more than a haze needs, and taking the high ones is what keeps the
            // low bits of a weak avalanche out of the field.
            return static_cast<float>(h >> 16u) / 65535.0f;
        }

        /// Trilinear value noise at `at`, on a lattice that repeats every `period` cells along every
        /// axis — the reference renderer's own `fog_noise`, smoothstepped so the lattice does not
        /// show as a grid of creases.
        float noiseAt(const osg::Vec3f& at, std::int32_t period, std::uint32_t seed)
        {
            const auto x0 = static_cast<std::int32_t>(std::floor(at.x()));
            const auto y0 = static_cast<std::int32_t>(std::floor(at.y()));
            const auto z0 = static_cast<std::int32_t>(std::floor(at.z()));

            const auto smooth = [](float t) { return t * t * (3.0f - 2.0f * t); };
            const osg::Vec3f f(smooth(at.x() - static_cast<float>(x0)), smooth(at.y() - static_cast<float>(y0)),
                smooth(at.z() - static_cast<float>(z0)));

            return trilinear(f, [&](std::int32_t dx, std::int32_t dy, std::int32_t dz) {
                return valueAt(x0 + dx, y0 + dy, z0 + dz, period, seed);
            });
        }

        /// What a trilinear sampler hands back at `at`, in texels, over a wrapping level of `size`
        /// texels a side with each texel's own value at its centre.
        float sampledAt(const std::vector<float>& field, std::int32_t size, const osg::Vec3f& at)
        {
            const osg::Vec3f grid(at.x() - 0.5f, at.y() - 0.5f, at.z() - 0.5f);

            const auto x0 = static_cast<std::int32_t>(std::floor(grid.x()));
            const auto y0 = static_cast<std::int32_t>(std::floor(grid.y()));
            const auto z0 = static_cast<std::int32_t>(std::floor(grid.z()));

            const osg::Vec3f f(grid.x() - static_cast<float>(x0), grid.y() - static_cast<float>(y0),
                grid.z() - static_cast<float>(z0));

            return trilinear(f, [&](std::int32_t dx, std::int32_t dy, std::int32_t dz) {
                const std::size_t index
                    = (static_cast<std::size_t>(wrapped(z0 + dz, size)) * static_cast<std::size_t>(size)
                          + static_cast<std::size_t>(wrapped(y0 + dy, size)))
                        * static_cast<std::size_t>(size)
                    + static_cast<std::size_t>(wrapped(x0 + dx, size));
                return field[index];
            });
        }

        /// Stretches `field` about its own mean until what a sampler reads from it has the spread every
        /// level shares. Measured through the sampler and not off the texels, because a trilinear tap
        /// clusters nearer the mean, more the fewer texels a level has. Clamped, because eight bits hold
        /// `[0, 1]`; `theTailTheStorageCannotHoldIsNegligible` says what that costs.
        void normalise(std::vector<float>& field, std::int32_t size)
        {
            constexpr std::array<float, 4> taps{ 0.125f, 0.375f, 0.625f, 0.875f };

            double total = 0.0;
            double squares = 0.0;
            std::size_t count = 0;
            for (std::int32_t z = 0; z < size; ++z)
                for (std::int32_t y = 0; y < size; ++y)
                    for (std::int32_t x = 0; x < size; ++x)
                        for (const float w : taps)
                            for (const float v : taps)
                                for (const float u : taps)
                                {
                                    const double read = double{ sampledAt(field, size,
                                        osg::Vec3f(static_cast<float>(x) + u, static_cast<float>(y) + v,
                                            static_cast<float>(z) + w)) };
                                    total += read;
                                    squares += read * read;
                                    ++count;
                                }

            const double mean = total / static_cast<double>(count);
            const double spread = std::sqrt(std::max(squares / static_cast<double>(count) - mean * mean, 0.0));
            const double scale = spread > 0.0 ? double{ Shaders::FOG_FIELD_SPREAD } / spread : 0.0;

            for (float& value : field)
                value = std::clamp(static_cast<float>(0.5 + (double{ value } - mean) * scale), 0.0f, 1.0f);
        }

        /// The eight texels over each texel of the level below, averaged.
        std::vector<float> halved(const std::vector<float>& field, std::int32_t level)
        {
            const std::int32_t size = sizeAt(level);
            const std::int32_t half = sizeAt(level + 1);
            std::vector<float> out(
                static_cast<std::size_t>(half) * static_cast<std::size_t>(half) * static_cast<std::size_t>(half), 0.0f);

            for (std::int32_t z = 0; z < half; ++z)
                for (std::int32_t y = 0; y < half; ++y)
                    for (std::int32_t x = 0; x < half; ++x)
                    {
                        float total = 0.0f;
                        for (std::int32_t corner = 0; corner < 8; ++corner)
                        {
                            const std::size_t at
                                = (static_cast<std::size_t>(2 * z + ((corner >> 2) & 1))
                                          * static_cast<std::size_t>(size)
                                      + std::size_t{ 2 } * static_cast<std::size_t>(y) + ((corner >> 1) & 1))
                                    * static_cast<std::size_t>(size)
                                + std::size_t{ 2 } * static_cast<std::size_t>(x) + (corner & 1);
                            total += field[at];
                        }

                        out[(static_cast<std::size_t>(z) * static_cast<std::size_t>(half) + static_cast<std::size_t>(y))
                                * static_cast<std::size_t>(half)
                            + static_cast<std::size_t>(x)] = total * 0.125f;
                    }

            return out;
        }
    }

    std::vector<std::uint8_t> makeFogNoise()
    {
        // Two fields and not one, because the shape and the displacement are read together. The
        // domain is warped by a noise of its own, and a warp is a vector: taking it from one channel
        // means a second fetch at a second place, where two channels of one fetch are already there.
        std::array<std::vector<float>, 2> channels;
        for (std::uint32_t channel = 0; channel < channels.size(); ++channel)
        {
            channels[channel].resize(static_cast<std::size_t>(sSize) * sSize * sSize);

            for (std::int32_t z = 0; z < sSize; ++z)
                for (std::int32_t y = 0; y < sSize; ++y)
                    for (std::int32_t x = 0; x < sSize; ++x)
                    {
                        // The texel's centre, which is where a sampler puts the texel's own value.
                        const osg::Vec3f unit((static_cast<float>(x) + 0.5f) / static_cast<float>(sSize),
                            (static_cast<float>(y) + 0.5f) / static_cast<float>(sSize),
                            (static_cast<float>(z) + 0.5f) / static_cast<float>(sSize));

                        // Four texels a cell and one octave. A lattice finer than that aliases
                        // into the level it is drawn at, and the chain then averages a mistake rather
                        // than the field; a second octave is what `fogShape`'s scales are for.
                        channels[channel][(static_cast<std::size_t>(z) * sSize + static_cast<std::size_t>(y)) * sSize
                            + static_cast<std::size_t>(x)]
                            = noiseAt(unit * static_cast<float>(sCells), sCells, 0x9e3779b9u * (channel + 1u));
                    }
        }

        std::vector<std::uint8_t> noise;
        noise.reserve(sFogFieldBytes);
        for (std::int32_t level = 0; level < sLevels; ++level)
        {
            assert(noise.size() == fogFieldOffsetAt(static_cast<std::uint32_t>(level)));

            for (auto& channel : channels)
                normalise(channel, sizeAt(level));

            const std::size_t count = static_cast<std::size_t>(sizeAt(level)) * static_cast<std::size_t>(sizeAt(level))
                * static_cast<std::size_t>(sizeAt(level));
            for (std::size_t at = 0; at < count; ++at)
                for (const auto& channel : channels)
                    noise.push_back(static_cast<std::uint8_t>(std::lround(channel[at] * 255.0f)));

            if (level + 1 < sLevels)
                for (auto& channel : channels)
                    channel = halved(channel, level);
        }

        assert(noise.size() == sFogFieldBytes);
        return noise;
    }
}
