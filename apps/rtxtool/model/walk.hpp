#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <glm/vec3.hpp>

#include "place.hpp"

namespace RtxTool {
class BlockFile;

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

/// The size a file calls `name`, or nothing where it is none: a creature's id, then. Never the largest of a place,
/// which another place has another of.
std::optional<WalkerSize> walkerNamed(std::string_view name);

/// One leg somebody walks: who, in which cell, and between which two places.
struct Walk {
    std::string mName;
    CellAddress mCell;

    /// A size by its name, or a creature's id.
    std::string mWalker;
    glm::vec3 mFrom;
    glm::vec3 mTo;

    bool operator==(const Walk&) const = default;
};

/// What `walks.cfg` names: legs found by hand, and cells whose own legs are walked.
struct WalkList {
    std::vector<Walk> mWalks;
    std::vector<CellAddress> mCells;
};

/// The list `file` states: a section with a `from` and a `to` is a leg, one with a `cell` alone a cell. Refused by
/// `file` where a section is neither, or a name comes twice.
WalkList readWalks(const BlockFile& file);

/// The `walks.cfg` section for `walk`, ready to paste: numbers a float reads back to the bit. `came` is what came of
/// it, as a comment.
std::string describeWalk(const Walk& walk, std::string_view came);

/// How a walk stands.
enum class WalkEnd : std::uint8_t {
    Walking,
    Arrived,
    /// It walks no more, and is not where it was sent.
    GaveUp,
    Stuck,
    OutOfTime,
    /// The navigator has no way there, and what the AI falls back to did not lead there soon.
    NoWay,
};

/// What a walker is at.
enum class Travel : std::uint8_t {
    /// It means to get nowhere any more.
    Over,
    /// The navigator gave it a way.
    OnAWay,
    /// It goes by what the AI falls back to where the navigator has none.
    WithoutAWay,
};

/// The end as a record spells it.
std::string_view nameOf(WalkEnd end);

/// The end a record spells `name`, or nothing.
std::optional<WalkEnd> walkEndNamed(std::string_view name);

/// Tells how a walk ends off where its walker stands each frame.
class WalkWatch {
public:
    /// A walker that stays within this of one place for this long is stuck.
    static constexpr float sStuckWithin = 64.0f;
    static constexpr float sStuckSeconds = 10.0f;

    /// One without a way is let go of after this long: a goal close by is reached without, and no other is.
    static constexpr float sNoWaySeconds = 10.0f;

    /// The longest a walk is watched: a person crosses four cells in it.
    static constexpr float sSecondsMost = 180.0f;

    /// @param reach how far from `to`, along the ground, its walker counts as there.
    WalkWatch(const glm::vec3& from, const glm::vec3& to, float reach)
        : mTo(to)
        , mReach(reach)
        , mAnchor(from) {}

    /// The walker stands at `at` after `seconds` more.
    WalkEnd step(const glm::vec3& at, Travel travel, float seconds);

    /// How long the walk took so far.
    float getSeconds() const { return mSeconds; }

private:
    glm::vec3 mTo;
    float mReach;

    /// Where it was when it last got anywhere, and how long ago.
    glm::vec3 mAnchor;
    float mSinceMoved = 0.0f;
    float mSinceWay = 0.0f;
    float mSeconds = 0.0f;
};
} // namespace RtxTool
