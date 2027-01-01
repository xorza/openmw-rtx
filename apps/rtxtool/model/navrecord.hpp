#pragma once

#include <compare>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <glm/vec3.hpp>

#include "walk.hpp"

namespace RtxTool {
class BlockFile;

/// An edge of a cell's pathgrid, by the numbers of the nodes it joins, the lower first.
struct GridEdge {
    std::uint32_t mFrom = 0;
    std::uint32_t mTo = 0;

    auto operator<=>(const GridEdge&) const = default;
};

/// Whether a way of `way` units answers an edge of `edge`: not one that leads round. A lost doorway mostly shows as a
/// longer way and seldom as none.
bool isDirect(float way, float edge);

/// The edges with no way, and those whose way leads round (`isDirect`), each in order.
struct EdgesFailed {
    std::vector<GridEdge> mLost;
    std::vector<GridEdge> mRound;

    bool operator==(const EdgesFailed&) const = default;
};

/// What the mesh of one size answered for the edges of one cell's pathgrid. Morrowind's own actors walk each edge
/// straight, so each is a question with a known answer.
struct EdgesAsked {
    std::string mCell;

    /// The walker's size by its name, and what that came to in this content.
    std::string mWalker;
    glm::vec3 mHalfExtents;

    std::uint32_t mAsked = 0;

    /// Over the ground alone.
    EdgesFailed mGround{};

    /// Of those with no way over the ground, asked again with the pathgrid's own links allowed, as the game asks. None
    /// in the record of a run from before they were.
    std::optional<EdgesFailed> mLinked{};

    bool operator==(const EdgesAsked&) const = default;
};

/// An edge worth a look, and why.
struct EdgeNoted {
    std::string mCell;
    std::string mWalker;
    GridEdge mEdge;
    std::string mWhy;

    bool operator==(const EdgeNoted&) const = default;
};

/// The edges of `now` that answer worse than in `before`, an earlier record's. A place or a size only one of them holds
/// is no answer to compare.
std::vector<EdgeNoted> findWorse(std::span<const EdgesAsked> now, std::span<const EdgesAsked> before);

/// Those that answer better, which a change is made for.
std::vector<EdgeNoted> findBetter(std::span<const EdgesAsked> now, std::span<const EdgesAsked> before);

/// The edges a walker is refused and a larger one of the same cell is not: a larger one's floor lies in a smaller's, so
/// either the two were asked from different places or a mesh is wrong. Larger in every axis, since a flat, wide
/// creature passes where a tall, narrow one does not.
std::vector<EdgeNoted> findCrossed(std::span<const EdgesAsked> asked);

/// The record as `readEdges` takes it back.
std::string describeEdges(std::span<const EdgesAsked> asked);
std::vector<EdgesAsked> readEdges(const BlockFile& file);

/// The edges as `readNoted` takes them back.
std::string describeNoted(std::span<const EdgeNoted> edges);
std::vector<EdgeNoted> readNoted(const BlockFile& file);

/// What was asked of the pathgrids' edges, by one run or by the parts of one.
struct EdgesRecord {
    std::vector<EdgesAsked> mEdges;

    /// The edges a larger walker has a way over and a smaller has none, from the same two places.
    std::vector<EdgeNoted> mCrossed;
};

/// The records of `parts` as one, by the name of its cells: the same however the places were shared out.
EdgesRecord joinEdges(std::vector<EdgesRecord> parts);

/// How the edges came out over every place, a line a size.
std::string summarizeEdges(std::span<const EdgesAsked> asked);

/// How a leg came out.
struct WalkMet {
    std::string mName;
    WalkEnd mEnd = WalkEnd::Walking;
    float mSeconds = 0.0f;

    /// How its path was found when last seen.
    std::string mOrigin;

    bool operator==(const WalkMet&) const = default;
};

std::string describeWalks(std::span<const WalkMet> met);
std::vector<WalkMet> readWalksMet(const BlockFile& file);

/// The legs of `now` that did not arrive and did in `before`.
std::vector<std::string> findWorse(std::span<const WalkMet> now, std::span<const WalkMet> before);

/// Those that arrived and did not before.
std::vector<std::string> findBetter(std::span<const WalkMet> now, std::span<const WalkMet> before);

/// How many arrived, a line.
std::string summarizeWalks(std::span<const WalkMet> met);
} // namespace RtxTool
