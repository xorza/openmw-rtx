#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <osg/Vec3f>

#include "place.hpp"

namespace RtxTool {
/// Which walker, by its size among those the content holds, so a mod's giant is met without its name.
enum class WalkerSize : std::uint8_t {
    Smallest,
    Person,
    /// Of the creatures about where it is asked for.
    LargestHere,
    Largest,
};

constexpr std::size_t sWalkerSizeCount = 4;

/// The size as `walks.cfg` and a title spell it.
std::string_view nameOf(WalkerSize size);

/// One leg somebody walks: who, in which cell, and between which two places.
struct Walk {
    CellAddress mCell;

    /// A size by its name, or a creature's id, which is what the largest of a place is written as: another place has
    /// another.
    std::string mWalker;
    osg::Vec3f mFrom;
    osg::Vec3f mTo;
};

/// How a walk stands.
enum class WalkEnd : std::uint8_t {
    Walking,
    Arrived,
    Stuck,
};

/// Tells how a walk ends off where its walker stands each frame.
class WalkWatch {
public:
    /// A walker that stays within this of one place for this long is stuck.
    static constexpr float sStuckWithin = 64.0f;
    static constexpr float sStuckSeconds = 10.0f;

    explicit WalkWatch(const osg::Vec3f& from)
        : mAnchor(from) {}

    /// The walker stands at `at` after `seconds` more, and `travels` while it still means to get there.
    WalkEnd step(const osg::Vec3f& at, bool travels, float seconds);

    /// How long the walk took so far.
    float getSeconds() const { return mSeconds; }

private:
    /// Where it was when it last got anywhere, and how long ago.
    osg::Vec3f mAnchor;
    float mSinceMoved = 0.0f;
    float mSeconds = 0.0f;
};

/// The `walks.cfg` section for `walk`, ready to paste, called `name`: numbers a float reads back to the bit. `came`
/// is what came of it, as a comment.
std::string describeWalk(const Walk& walk, std::string_view name, std::string_view came);
} // namespace RtxTool
