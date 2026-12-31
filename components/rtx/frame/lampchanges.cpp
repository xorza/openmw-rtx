#include "lampchanges.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <tuple>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <components/common/math/glmcompare.hpp> // IWYU pragma: keep: glm's operator<=>, which the comparisons call

namespace Rtx {
namespace {
using Shaders::GpuLampChange;
using Shaders::GpuLampSphere;

/// The order the two frames' lamps are merged in: any order that tells two lamps apart, and holds the
/// same lamp the same.
bool byPlace(const GpuLampSphere& a, const GpuLampSphere& b) {
    return std::tie(a.mCentre, a.mReach, a.mSource) < std::tie(b.mCentre, b.mReach, b.mSource);
}

/// How far from `eye` the light of `sphere` begins: nought inside its reach.
float nearness(const GpuLampSphere& sphere, const glm::vec3& eye) {
    return std::max(glm::length(sphere.mCentre - eye) - sphere.mReach, 0.0f);
}

/// No lamp where `sphere` is: what a change from or to nothing stands for, at the same place so the
/// shader's arithmetic on it stays finite.
GpuLampSphere absentAt(const GpuLampSphere& sphere) {
    return GpuLampSphere{ .mCentre = sphere.mCentre, .mReach = 0.0f, .mSource = sphere.mSource };
}

/// Puts the `Shaders::LAMP_CHANGES_MOST` of `items` that `near` puts nearest first, in that order, ties
/// broken by `key`, and drops the rest.
template <class T, class Near, class Key>
void keepNearest(std::vector<T>& items, Near near, Key key) {
    const std::size_t kept = std::min<std::size_t>(items.size(), Shaders::LAMP_CHANGES_MOST);
    std::partial_sort(
        items.begin(), items.begin() + static_cast<std::ptrdiff_t>(kept), items.end(), [&](const T& a, const T& b) {
            const float nearA = near(a);
            const float nearB = near(b);
            if (nearA != nearB) {
                return nearA < nearB;
            }
            return key(a, b);
        }
    );
    items.resize(kept);
}
} // namespace

void LampChanges::see(const std::span<const Light> lights, const SceneOrigin& origin) {
    mSeenAbout = origin;
    mSeen.clear();
    mSeen.reserve(lights.size());
    for (const Light& light : lights) {
        mSeen.push_back(
            GpuLampSphere{ .mCentre = light.mPosition, .mReach = light.mReach, .mSource = light.mSourceRadius }
        );
    }
}

void LampChanges::carrySpent() {
    const glm::dvec3 shift = mSpentAbout.getWorld() - mSeenAbout.getWorld();
    const auto widest
        = [](const glm::vec3& at) { return std::max({ std::abs(at.x), std::abs(at.y), std::abs(at.z) }); };

    for (GpuLampSphere& spent : mSpent) {
        const glm::vec3 carried(glm::dvec3(spent.mCentre) + shift);

        // A float's step at a coordinate is no more than the coordinate times the epsilon, and the three
        // halves of one come to under two.
        const float within
            = 2.0f * std::numeric_limits<float>::epsilon() * std::max(widest(spent.mCentre), widest(carried));

        // Sorted by `byPlace`, which is by `x` first.
        const auto first = std::ranges::lower_bound(mSeen, carried.x - within, {}, [](const GpuLampSphere& lamp) {
            return lamp.mCentre.x;
        });
        const auto last
            = std::upper_bound(first, mSeen.end(), carried.x + within, [](const float x, const GpuLampSphere& lamp) {
                  return x < lamp.mCentre.x;
              });
        const auto stands = std::find_if(first, last, [&](const GpuLampSphere& seen) {
            return std::abs(seen.mCentre.y - carried.y) <= within && std::abs(seen.mCentre.z - carried.z) <= within
                && seen.mReach == spent.mReach && seen.mSource == spent.mSource;
        });
        spent.mCentre = stands != last ? stands->mCentre : carried;
    }

    std::ranges::sort(mSpent, byPlace);
    mSpentAbout = mSeenAbout;
}

std::span<const GpuLampChange> LampChanges::spend(const glm::vec3& eye) {
    std::ranges::sort(mSeen, byPlace);
    if (mSpentAbout != mSeenAbout) {
        carrySpent();
    }

    mWent.clear();
    mWent.reserve(mSpent.size());
    std::ranges::set_difference(mSpent, mSeen, std::back_inserter(mWent), byPlace);
    mCame.clear();
    mCame.reserve(mSeen.size());
    std::ranges::set_difference(mSeen, mSpent, std::back_inserter(mCame), byPlace);
    mSpent.assign(mSeen.begin(), mSeen.end());

    // **The nearest of each side before they are paired**, which bounds the pairing's work: a change is
    // kept by the nearer of its two lamps, which is among these wherever the change is. Its partner may
    // not be, and a lamp whose partner was cut stands alone, which drops the history where it moved whole
    // and not by how far it moved.
    const auto sphereNearness = [&](const GpuLampSphere& sphere) { return nearness(sphere, eye); };
    keepNearest(mWent, sphereNearness, byPlace);
    keepNearest(mCame, sphereNearness, byPlace);

    mChanges.clear();
    mChanges.reserve(mWent.size() + mCame.size());
    mPaired.assign(mCame.size(), false);
    for (const GpuLampSphere& went : mWent) {
        std::optional<std::size_t> partner;
        float partnerDistance = std::numeric_limits<float>::infinity();
        for (std::size_t came = 0; came < mCame.size(); ++came) {
            const float distance = glm::length(mCame[came].mCentre - went.mCentre);
            if (!mPaired[came] && distance < went.mReach + mCame[came].mReach && distance < partnerDistance) {
                partner = came;
                partnerDistance = distance;
            }
        }

        if (partner.has_value()) {
            mPaired[*partner] = true;
        }
        mChanges.push_back(
            GpuLampChange{ .mFrom = went, .mTo = partner.has_value() ? mCame[*partner] : absentAt(went) }
        );
    }
    for (std::size_t came = 0; came < mCame.size(); ++came) {
        if (!mPaired[came]) {
            mChanges.push_back(GpuLampChange{ .mFrom = absentAt(mCame[came]), .mTo = mCame[came] });
        }
    }

    keepNearest(
        mChanges,
        [&](const GpuLampChange& change) { return std::min(nearness(change.mFrom, eye), nearness(change.mTo, eye)); },
        [](const GpuLampChange& a, const GpuLampChange& b) {
            if (byPlace(a.mFrom, b.mFrom) || byPlace(b.mFrom, a.mFrom)) {
                return byPlace(a.mFrom, b.mFrom);
            }
            return byPlace(a.mTo, b.mTo);
        }
    );

    for (GpuLampChange& change : mChanges) {
        change.mFrom.mCentre -= eye;
        change.mTo.mCentre -= eye;
    }
    return mChanges;
}
} // namespace Rtx
