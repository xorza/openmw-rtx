#include "displacement.hpp"

#include <algorithm>

namespace MWMechanics {
bool Displacement::update(const osg::Vec3f& position, const float tolerance) {
    // By the frames that moved it, never the one that begins: after a long frame that one allows too little.
    const bool isMoved = mLast.has_value()
        && (position - mLast->mPosition).length() > std::max(mLast->mTolerance, mLast->mToleranceBefore);
    mLast = Last{ .mPosition = position,
        .mTolerance = tolerance,
        .mToleranceBefore = mLast.has_value() ? mLast->mTolerance : tolerance };
    return isMoved;
}
} // namespace MWMechanics
