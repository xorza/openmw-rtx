#include "uvdensity.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <limits>

#include "mesh.hpp"

namespace Rtx
{
    namespace
    {
        /// The smallest ratio over the triangles of one set, `coords`, as `coneBaseOf` reads each: where either area is
        /// not greater than nought, the shader reads the finest level, which a ratio of nought states.
        float sparsestOf(const std::span<const osg::Vec3f> positions, const std::span<const osg::Vec2f> coords,
            const std::span<const std::uint32_t> indices)
        {
            if (indices.empty())
                return std::numeric_limits<float>::infinity();
            if (coords.empty())
                return 0.0f;

            const auto at = [&](const std::uint32_t vertex) { return coords[vertex]; };
            float sparsest = std::numeric_limits<float>::infinity();
            for (std::size_t corner = 0; corner < indices.size(); corner += 3)
            {
                const std::uint32_t a = indices[corner];
                const std::uint32_t b = indices[corner + 1];
                const std::uint32_t c = indices[corner + 2];

                // The shader's own expressions: the cross product's length, and the determinant's magnitude.
                const float area = ((positions[b] - positions[a]) ^ (positions[c] - positions[a])).length();
                const osg::Vec2f firstEdge = at(b) - at(a);
                const osg::Vec2f secondEdge = at(c) - at(a);
                const float uvArea = std::abs(firstEdge.x() * secondEdge.y() - secondEdge.x() * firstEdge.y());
                if (!(area > 0.0f) || !(uvArea > 0.0f))
                    return 0.0f;

                sparsest = std::min(sparsest, uvArea / area);
            }
            return sparsest;
        }
    }

    UvDensity uvDensityOf(const std::span<const osg::Vec3f> positions, const std::span<const osg::Vec2f> first,
        const std::span<const osg::Vec2f> extra, const std::span<const std::uint32_t> indices)
    {
        const std::uint32_t sets = extraSetsOf(extra.size(), positions.size());
        assert(indices.size() % 3 == 0 && "indices that are not whole triangles");
        assert((first.empty() || first.size() == positions.size()) && "a first set apart from the positions");
        assert(extra.size() == std::size_t{ sets } * positions.size() && "extra sets apart from the positions");
        assert(std::ranges::all_of(indices, [&](const std::uint32_t at) { return at < positions.size(); })
            && "an index past the positions");

        // A mesh with no set past the first reads none of it, which every unit reads as the first.
        float extraLeast = sets == 0 ? sparsestOf(positions, {}, indices) : std::numeric_limits<float>::infinity();
        for (std::uint32_t set = 0; set < sets; ++set)
            extraLeast = std::min(extraLeast,
                sparsestOf(positions, extra.subspan(std::size_t{ set } * positions.size(), positions.size()), indices));
        return UvDensity{ .mFirst = sparsestOf(positions, first, indices), .mExtra = extraLeast };
    }
}
