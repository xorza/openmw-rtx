#include "sequencestack.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

#include "loadinglistener.hpp"

namespace Loading {
namespace {
/// What the first `count` stages weigh.
float weigh(const std::vector<Stage>& stages, const std::size_t count) {
    float weight = 0.f;
    for (std::size_t i = 0; i < count; ++i) {
        weight += stages[i].mWeight;
    }
    return weight;
}
} // namespace

void SequenceStack::open() {
    if (!isOpen()) {
        mPlace = 0.f;
        mSequences.emplace_back();
        return;
    }
    Sequence load;
    load.mBegin = mPlace;
    load.mDivided = mPlace;
    load.mEnd = mSequences.back().mEnd;
    load.mLast = load.mEnd;
    mSequences.push_back(std::move(load));
}

bool SequenceStack::close() {
    assert(isOpen() && "a load ended that was not open");
    mPlace = std::max(mPlace, mSequences.back().mLast);
    mSequences.pop_back();
    return !isOpen();
}

void SequenceStack::setStages(std::vector<Stage> stages) {
    Sequence& load = mSequences.back();
    load.mStages = std::move(stages);
    load.mStartedStages = 0;
    load.mBegin = mPlace;
    load.mDivided = mPlace;
    load.mEnd = weigh(load.mStages, load.mStages.size()) > 0.f ? mPlace : load.mLast;
    setItems(0, ItemBar::PerItem);
    setRange(0);
}

void SequenceStack::startStage() {
    Sequence& load = mSequences.back();
    if (load.mStartedStages == load.mStages.size()) {
        return;
    }
    const float all = weigh(load.mStages, load.mStages.size());
    if (all > 0.f) {
        load.mBegin = std::lerp(load.mDivided, load.mLast, weigh(load.mStages, load.mStartedStages) / all);
        load.mEnd = std::lerp(load.mDivided, load.mLast, weigh(load.mStages, load.mStartedStages + 1) / all);
    }
    ++load.mStartedStages;
    setItems(0, ItemBar::PerItem);
    setRange(0);
}

void SequenceStack::setItems(const std::size_t count, const ItemBar bar) {
    Sequence& load = mSequences.back();
    load.mItemCount = count;
    load.mStartedItems = 0;
    load.mItemBar = bar;
}

void SequenceStack::startItem(const std::size_t range) {
    ++mSequences.back().mStartedItems;
    setRange(range);
}

void SequenceStack::setRange(const std::size_t range) {
    mSequences.back().mRange = range;
    mSequences.back().mProgress = 0;
    advance();
}

void SequenceStack::setProgress(const std::size_t value) {
    mSequences.back().mProgress = std::min(value, mSequences.back().mRange);
    advance();
}

void SequenceStack::increaseProgress(const std::size_t increase) {
    setProgress(mSequences.back().mProgress + increase);
}

std::string_view SequenceStack::getStageLabel() const {
    for (std::size_t at = mSequences.size() - 1; at > 0; --at) {
        const Sequence& load = mSequences[at];
        if (load.mStartedStages > 0 && !load.mStages[load.mStartedStages - 1].mLabel.empty()) {
            return load.mStages[load.mStartedStages - 1].mLabel;
        }
    }
    return {};
}

ItemCount SequenceStack::getItems() const {
    return ItemCount{ .mStarted = mSequences.back().mStartedItems, .mCount = mSequences.back().mItemCount };
}

void SequenceStack::advance() {
    if (!isOpen()) {
        return;
    }
    const Sequence& load = mSequences.back();
    // One more than the range, as a step done is not yet the load done.
    float fill = static_cast<float>(load.mProgress) / static_cast<float>(load.mRange + 1);
    if (load.mItemBar == ItemBar::Shared && load.mStartedItems > 0 && load.mItemCount > 0) {
        const std::size_t before = std::min(load.mStartedItems, load.mItemCount) - 1;
        fill = (static_cast<float>(before) + fill) / static_cast<float>(load.mItemCount);
    }
    mPlace = std::max(mPlace, std::lerp(load.mBegin, load.mEnd, fill));
}
} // namespace Loading
