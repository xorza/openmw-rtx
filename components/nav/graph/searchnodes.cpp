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

#include "searchnodes.hpp"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace Nav {
namespace {
/// Thomas Wang's.
std::uint32_t hash(const PolygonRef polygon) {
    auto bits = static_cast<std::uint32_t>(polygon);
    bits += ~(bits << 15);
    bits ^= bits >> 10;
    bits += bits << 3;
    bits ^= bits >> 6;
    bits += ~(bits << 11);
    bits ^= bits >> 16;
    return bits;
}
} // namespace

SearchNodes::SearchNodes(const std::size_t nodesMost)
    : mNodesMost(nodesMost)
    , mBuckets(std::bit_ceil(std::max<std::size_t>(nodesMost / 4, 1)), SearchNode::sNone) {
    assert(nodesMost > 0);
    assert(nodesMost <= SearchNode::sNone);
    mNodes.reserve(nodesMost);
    mOpen.reserve(nodesMost);
}

std::size_t SearchNodes::getBucket(const PolygonRef polygon) const {
    return hash(polygon) & (mBuckets.size() - 1);
}

void SearchNodes::clear() {
    std::ranges::fill(mBuckets, SearchNode::sNone);
    mNodes.clear();
    mOpen.clear();
}

SearchNode* SearchNodes::get(const PolygonRef polygon, const std::uint32_t entry) {
    std::uint16_t& bucket = mBuckets[getBucket(polygon)];
    for (std::uint16_t i = bucket; i != SearchNode::sNone; i = mNodes[i].mNext) {
        if (mNodes[i].mPolygon == polygon && mNodes[i].mEntry == entry) {
            return &mNodes[i];
        }
    }
    if (mNodes.size() == mNodesMost) {
        return nullptr;
    }
    SearchNode& node = mNodes.emplace_back();
    node.mPolygon = polygon;
    node.mEntry = entry;
    node.mNext = std::exchange(bucket, getIndex(node));
    return &node;
}

bool SearchNodes::isReached(
    const PolygonRef polygon,
    const glm::vec3& place,
    const float cost,
    const float areaCost
) const {
    for (std::uint16_t i = mBuckets[getBucket(polygon)]; i != SearchNode::sNone; i = mNodes[i].mNext) {
        const SearchNode& node = mNodes[i];
        if (node.mPolygon == polygon && node.mState != SearchNode::State::New
            && node.getCostTo(place, areaCost) <= cost) {
            return true;
        }
    }
    return false;
}

void SearchNodes::open(SearchNode& node) {
    if (node.mState != SearchNode::State::Open) {
        node.mState = SearchNode::State::Open;
        mOpen.push_back(&node);
        moveUp(mOpen.size() - 1, &node);
        return;
    }
    const auto at = std::ranges::find(mOpen, &node);
    assert(at != mOpen.end());
    moveUp(static_cast<std::size_t>(at - mOpen.begin()), &node);
}

SearchNode* SearchNodes::closeNearest() {
    if (mOpen.empty()) {
        return nullptr;
    }
    SearchNode* const nearest = mOpen.front();
    SearchNode* const last = mOpen.back();
    mOpen.pop_back();
    if (!mOpen.empty()) {
        // The way of the lesser child all the way down, and the last up from there: it was a leaf, and mostly is again.
        std::size_t at = 0;
        for (std::size_t child = 1; child < mOpen.size(); child = 2 * at + 1) {
            if (child + 1 < mOpen.size() && mOpen[child]->mTotal > mOpen[child + 1]->mTotal) {
                ++child;
            }
            mOpen[at] = mOpen[child];
            at = child;
        }
        moveUp(at, last);
    }
    nearest->mState = SearchNode::State::Closed;
    return nearest;
}

void SearchNodes::moveUp(std::size_t at, SearchNode* const node) {
    while (at > 0 && mOpen[(at - 1) / 2]->mTotal > node->mTotal) {
        mOpen[at] = mOpen[(at - 1) / 2];
        at = (at - 1) / 2;
    }
    mOpen[at] = node;
}
} // namespace Nav
