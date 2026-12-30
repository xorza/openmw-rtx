#include "walk.hpp"

#include <array>
#include <cstddef>
#include <format>

namespace RtxTool {
std::string_view nameOf(const WalkerSize size) {
    constexpr std::array<std::string_view, sWalkerSizeCount> names{ "smallest", "person", "largest here", "largest" };
    return names[static_cast<std::size_t>(size)];
}

WalkEnd WalkWatch::step(const osg::Vec3f& at, const bool travels, const float seconds) {
    mSeconds += seconds;
    if (!travels) {
        return WalkEnd::Arrived;
    }

    if ((at - mAnchor).length() > sStuckWithin) {
        mAnchor = at;
        mSinceMoved = 0.0f;
        return WalkEnd::Walking;
    }

    mSinceMoved += seconds;
    return mSinceMoved >= sStuckSeconds ? WalkEnd::Stuck : WalkEnd::Walking;
}

std::string describeWalk(const Walk& walk, const std::string_view name, const std::string_view came) {
    return std::format(
        "[{}]\n# {}\ncell = {}\nwalker = {}\nfrom = {}, {}, {}\nto = {}, {}, {}\n", name, came,
        walk.mCell.getSpelling(), walk.mWalker, walk.mFrom.x(), walk.mFrom.y(), walk.mFrom.z(), walk.mTo.x(),
        walk.mTo.y(), walk.mTo.z()
    );
}
} // namespace RtxTool
