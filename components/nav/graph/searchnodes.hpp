// Copyright (c) 2009-2010 Mikko Mononen memon@inside.org
//
// This software is provided 'as-is', without any express or implied
// warranty.  In no event will the authors be held liable for any damages
// arising from the use of this software.
// Permission is granted to anyone to use this software for any purpose,
// including commercial applications, and to alter it and redistribute it
// freely, subject to the following restrictions:
// 1. The origin of this software must not be misrepresented; you must not
//    claim that you wrote the original software. If you use this software
//    in a product, an acknowledgment in the product documentation would be
//    appreciated but is not required.
// 2. Altered source versions must be plainly marked as such, and must not be
//    misrepresented as being the original software.
// 3. This notice may not be removed or altered from any source distribution.
//
// This is an altered version of Detour (github.com/recastnavigation/recastnavigation), and not the original.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include "polygonref.hpp"

namespace Nav {
/// A polygon a search has come to.
struct SearchNode {
    static constexpr std::uint16_t sNone = 0xffff;

    enum class State : std::uint8_t { New, Open, Closed };

    /// Where on it the search goes on from.
    glm::vec3 mPlace;

    /// Of the way there, and with what is left to the goal at the least.
    float mCost = 0;
    float mTotal = 0;
    PolygonRef mPolygon = PolygonRef::None;

    /// The node it was come to from.
    std::uint16_t mParent = sNone;

    /// The next node whose polygon shares a bucket.
    std::uint16_t mNext = sNone;

    /// Which way it was come to, each at another place: over a connection, by that one, or from another tile.
    std::uint32_t mEntry = 0;
    State mState = State::New;

    /// Of the way there and straight on to `place`, at `areaCost`.
    float getCostTo(const glm::vec3& place, const float areaCost) const {
        return mCost + glm::length(place - mPlace) * areaCost;
    }
};

/// The nodes of one search, those still open in order of their total. A node stays where it is until `clear`.
class SearchNodes {
public:
    /// At most 65,535, what a node's index counts to.
    explicit SearchNodes(std::size_t nodesMost);

    void clear();

    /// The node of `polygon` come to by `entry`, made where there is none. Null where there is no room for it.
    SearchNode* get(PolygonRef polygon, std::uint32_t entry);

    /// Whether a way to `polygon` that is known, and straight over it at `areaCost`, gets to `place` for no more than
    /// `cost`. Any way on from there is then no longer by it.
    bool isReached(PolygonRef polygon, const glm::vec3& place, float cost, float areaCost) const;

    const SearchNode* getParent(const SearchNode& node) const {
        return node.mParent == SearchNode::sNone ? nullptr : &mNodes[node.mParent];
    }

    std::uint16_t getIndex(const SearchNode& node) const { return static_cast<std::uint16_t>(&node - mNodes.data()); }

    /// Opens `node`, whose total is new, or moves it up where it is open already.
    void open(SearchNode& node);

    /// Closes the open node of the least total and answers it, or null where none is open.
    SearchNode* closeNearest();

    std::size_t getCount() const { return mNodes.size(); }

    std::size_t getCountMost() const { return mNodesMost; }

private:
    const std::size_t mNodesMost;

    /// Reserved whole, so none moves.
    std::vector<SearchNode> mNodes;

    /// The first node of each.
    std::vector<std::uint16_t> mBuckets;

    /// A heap of the open ones, the least total first.
    std::vector<SearchNode*> mOpen;

    std::size_t getBucket(PolygonRef polygon) const;

    void moveUp(std::size_t at, SearchNode* node);
};
} // namespace Nav
