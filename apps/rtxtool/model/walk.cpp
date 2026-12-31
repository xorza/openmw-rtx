#include "walk.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

#include <osg/Vec2f>

#include "blockfile.hpp"

namespace RtxTool {
namespace {
constexpr std::array<std::string_view, sWalkerSizeCount> sSizeNames{ "smallest", "person", "largest here", "largest" };

constexpr std::array<std::string_view, 5> sEndNames{ "walking", "arrived", "gave up", "stuck", "out of time" };
} // namespace

std::string_view nameOf(const WalkerSize size) {
    return sSizeNames[static_cast<std::size_t>(size)];
}

std::optional<WalkerSize> walkerNamed(const std::string_view name) {
    const auto found = std::ranges::find(sSizeNames, name);
    if (found == sSizeNames.end()) {
        return std::nullopt;
    }
    const auto size = static_cast<WalkerSize>(found - sSizeNames.begin());
    return size == WalkerSize::LargestHere ? std::nullopt : std::optional(size);
}

std::string_view nameOf(const WalkEnd end) {
    return sEndNames[static_cast<std::size_t>(end)];
}

std::optional<WalkEnd> walkEndNamed(const std::string_view name) {
    const auto found = std::ranges::find(sEndNames, name);
    return found == sEndNames.end() ? std::nullopt : std::optional(static_cast<WalkEnd>(found - sEndNames.begin()));
}

WalkList readWalks(const BlockFile& file) {
    WalkList list;
    for (const Block& block : file.getBlocks()) {
        for (const Block& earlier : file.getBlocks()) {
            if (&earlier == &block) {
                break;
            }
            if (earlier.mName == block.mName) {
                file.refuseRepeat(block, earlier, "walk");
            }
        }

        CellAddress cell;
        std::string walker(nameOf(WalkerSize::Person));
        std::optional<osg::Vec3f> from;
        std::optional<osg::Vec3f> to;
        bool names = false;
        for (const BlockField& field : block.mFields) {
            if (field.mName == "cell") {
                cell = CellAddress(field.mValue);
            } else if (field.mName == "walker") {
                walker = field.mValue;
                names = true;
            } else if (field.mName == "from") {
                from = file.point(field).narrowed();
            } else if (field.mName == "to") {
                to = file.point(field).narrowed();
            } else {
                file.refuseUnknown(field, "walk");
            }
        }

        if (cell.empty()) {
            file.refuse(block.mLine, "walk \"" + block.mName + "\" names no cell");
        }
        if (from.has_value() != to.has_value()) {
            file.refuse(block.mLine, "walk \"" + block.mName + "\" names one end of a leg and not the other");
        }
        if (from.has_value()) {
            list.mWalks.push_back(
                Walk{ .mName = block.mName, .mCell = cell, .mWalker = std::move(walker), .mFrom = *from, .mTo = *to }
            );
        } else if (names) {
            file.refuse(block.mLine, "walk \"" + block.mName + "\" names a walker and no leg for it");
        } else {
            list.mCells.push_back(std::move(cell));
        }
    }
    return list;
}

std::string describeWalk(const Walk& walk, const std::string_view came) {
    return std::format(
        "[{}]\n# {}\ncell = {}\nwalker = {}\nfrom = {}, {}, {}\nto = {}, {}, {}\n", walk.mName, came,
        walk.mCell.getSpelling(), walk.mWalker, walk.mFrom.x(), walk.mFrom.y(), walk.mFrom.z(), walk.mTo.x(),
        walk.mTo.y(), walk.mTo.z()
    );
}

WalkEnd WalkWatch::step(const osg::Vec3f& at, const bool travels, const float seconds) {
    mSeconds += seconds;
    if (!travels) {
        const float left = osg::Vec2f(at.x() - mTo.x(), at.y() - mTo.y()).length();
        return left <= mReach ? WalkEnd::Arrived : WalkEnd::GaveUp;
    }
    if (mSeconds >= sSecondsMost) {
        return WalkEnd::OutOfTime;
    }

    if ((at - mAnchor).length() > sStuckWithin) {
        mAnchor = at;
        mSinceMoved = 0.0f;
        return WalkEnd::Walking;
    }

    mSinceMoved += seconds;
    return mSinceMoved >= sStuckSeconds ? WalkEnd::Stuck : WalkEnd::Walking;
}
} // namespace RtxTool
