#include "slabcover.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <components/common/math/math.hpp>

namespace Rtx {
namespace {
/// What share of the triangle may stay uncovered and still count as covered. **The clip's own
/// rounding**: a cut point is rounded at about 1e-16 of the coordinates, so two covering
/// triangles meeting along a shared edge leave slivers around that share between them. A gap
/// in the content at a billionth of a triangle is far below a texel.
constexpr double sRoundingShare = 1.0e-9;

/// Twice the signed area of a polygon, positive where it winds counter-clockwise.
double twiceSignedArea(std::span<const glm::dvec2> polygon) {
    double sum = 0.0;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const glm::dvec2& p = polygon[i];
        const glm::dvec2& q = polygon[(i + 1) % polygon.size()];
        sum += p.x * q.y - q.x * p.y;
    }
    return sum;
}

/// Keeps the part of `polygon` on the side of the plane of height `height` that `below` names,
/// into `into`.
void clipHeight(const std::vector<glm::dvec3>& polygon, double height, bool below, std::vector<glm::dvec3>& into) {
    into.clear();
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const glm::dvec3& p = polygon[i];
        const glm::dvec3& q = polygon[(i + 1) % polygon.size()];
        const double sp = below ? height - p.z : p.z - height;
        const double sq = below ? height - q.z : q.z - height;
        if (sp >= 0.0) {
            into.push_back(p);
        }
        if ((sp > 0.0 && sq < 0.0) || (sp < 0.0 && sq > 0.0)) {
            into.push_back(p + (q - p) * (sp / (sp - sq)));
        }
    }
}

/// Cuts the convex `polygon` along the line through `from` and `to` into the part on its left,
/// `inside`, and the part on its right, `outside`.
void splitByLine(
    const std::vector<glm::dvec2>& polygon,
    const glm::dvec2& from,
    const glm::dvec2& to,
    std::vector<glm::dvec2>& inside,
    std::vector<glm::dvec2>& outside
) {
    inside.clear();
    outside.clear();
    const glm::dvec2 edge = to - from;
    const auto side = [&](const glm::dvec2& p) {
        const glm::dvec2 d = p - from;
        return edge.x * d.y - edge.y * d.x;
    };
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const glm::dvec2& p = polygon[i];
        const glm::dvec2& q = polygon[(i + 1) % polygon.size()];
        const double sp = side(p);
        const double sq = side(q);
        if (sp >= 0.0) {
            inside.push_back(p);
        }
        if (sp <= 0.0) {
            outside.push_back(p);
        }
        if ((sp > 0.0 && sq < 0.0) || (sp < 0.0 && sq > 0.0)) {
            const glm::dvec2 cut = p + (q - p) * (sp / (sp - sq));
            inside.push_back(cut);
            outside.push_back(cut);
        }
    }
}

struct Box2 {
    glm::dvec2 mMin;
    glm::dvec2 mMax;
};

Box2 boxOf(std::span<const glm::dvec2> polygon) {
    Box2 box{ .mMin = polygon.front(), .mMax = polygon.front() };
    for (const glm::dvec2& p : polygon) {
        box.mMin = glm::min(box.mMin, p);
        box.mMax = glm::max(box.mMax, p);
    }
    return box;
}

bool apart(const Box2& a, const Box2& b) {
    return a.mMax.x < b.mMin.x || b.mMax.x < a.mMin.x || a.mMax.y < b.mMin.y || b.mMax.y < a.mMin.y;
}
} // namespace

bool SlabCover::covers(
    std::span<const glm::vec3> positions,
    std::span<const std::uint32_t> indices,
    const std::uint32_t t,
    std::span<const std::uint32_t> candidates,
    const float reach
) {
    const auto corner = [&](std::uint32_t triangle, std::uint32_t which) {
        return glm::dvec3(positions[indices[3 * triangle + which]]);
    };

    // The triangle's own frame: its first edge along x, its normal along z, so a point's height
    // over the plane is its z and its place on the plane its x and y.
    const glm::dvec3 origin = corner(t, 0);
    glm::dvec3 normal = glm::cross(corner(t, 1) - origin, corner(t, 2) - origin);
    const double twiceArea = glm::length(normal);
    assert(twiceArea > 0.0 && "a triangle with no area has no plane to be covered over");
    normal /= twiceArea;
    glm::dvec3 along = corner(t, 1) - origin;
    Common::normalizeInPlace(along);
    const glm::dvec3 across = glm::cross(normal, along);
    const auto inFrame = [&](const glm::dvec3& p) {
        const glm::dvec3 d = p - origin;
        return glm::dvec3(glm::dot(d, along), glm::dot(d, across), glm::dot(d, normal));
    };

    // Counter-clockwise in its own frame, since the normal is the first edge across the second.
    mCorners.clear();
    for (std::uint32_t which = 0; which < 3; ++which) {
        const glm::dvec3 p = inFrame(corner(t, which));
        mCorners.emplace_back(p.x, p.y);
    }
    mStarts.assign({ 0, 3 });

    const double tolerance = sRoundingShare * twiceArea;

    // Twice the area of the pieces cut off too thin to be worth a place among the pieces: still
    // uncovered, and counted as such.
    double slivers = 0.0;
    for (const std::uint32_t cover : candidates) {
        assert(cover != t && "a triangle is no cover of itself");

        mSlab.clear();
        for (std::uint32_t which = 0; which < 3; ++which) {
            mSlab.push_back(inFrame(corner(cover, which)));
        }
        clipHeight(mSlab, reach, true, mSlabNext);
        clipHeight(mSlabNext, -static_cast<double>(reach), false, mSlab);
        if (mSlab.size() < 3) {
            continue;
        }

        mCover.clear();
        for (const glm::dvec3& p : mSlab) {
            mCover.emplace_back(p.x, p.y);
        }
        const double coverArea = twiceSignedArea(mCover);
        if (std::abs(coverArea) <= tolerance) {
            continue;
        }
        if (coverArea < 0.0) {
            std::ranges::reverse(mCover);
        }
        const Box2 coverBox = boxOf(mCover);

        mNextCorners.clear();
        mNextStarts.assign(1, 0);
        const auto keep = [&](std::span<const glm::dvec2> piece) {
            mNextCorners.insert(mNextCorners.end(), piece.begin(), piece.end());
            mNextStarts.push_back(static_cast<std::uint32_t>(mNextCorners.size()));
        };
        for (std::size_t piece = 0; piece + 1 < mStarts.size(); ++piece) {
            const std::span<const glm::dvec2> corners
                = std::span(mCorners).subspan(mStarts[piece], mStarts[piece + 1] - mStarts[piece]);
            if (apart(boxOf(corners), coverBox)) {
                keep(corners);
                continue;
            }

            // One piece outside each of the cover's edges, and what is inside all of them is
            // covered and goes.
            mInside.assign(corners.begin(), corners.end());
            for (std::size_t edge = 0; edge < mCover.size() && mInside.size() >= 3; ++edge) {
                splitByLine(mInside, mCover[edge], mCover[(edge + 1) % mCover.size()], mInsideNext, mOutside);
                if (mOutside.size() >= 3) {
                    const double outside = twiceSignedArea(mOutside);
                    if (outside > tolerance) {
                        keep(mOutside);
                    } else if (outside > 0.0) {
                        slivers += outside;
                    }
                }
                std::swap(mInside, mInsideNext);
            }
        }

        if (slivers > tolerance || mNextStarts.size() - 1 > sPieces) {
            return false;
        }
        std::swap(mCorners, mNextCorners);
        std::swap(mStarts, mNextStarts);
        if (mStarts.size() == 1) {
            return true;
        }
    }

    double uncovered = 0.0;
    for (std::size_t piece = 0; piece + 1 < mStarts.size(); ++piece) {
        uncovered += twiceSignedArea(std::span(mCorners).subspan(mStarts[piece], mStarts[piece + 1] - mStarts[piece]));
    }
    return uncovered + slivers <= tolerance;
}
} // namespace Rtx
