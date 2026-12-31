#pragma once

#include <cstddef>
#include <string_view>
#include <vector>

#include "loadinglistener.hpp"

namespace Loading {
/// How many of a load's items were begun, of how many.
struct ItemCount {
    std::size_t mStarted = 0;
    std::size_t mCount = 0;
};

/// **The loads open now, outermost first, and where the one bar stands** (`docs/architecture.md`, "A load owns a span
/// of the bar"). Each keeps its own stages, items and range, so a load inside another divides its share as the outer
/// one does and leaves the outer's place as it was.
class SequenceStack {
public:
    /// The outermost load takes the whole bar from its start, a nested one what is left of its parent's stage.
    void open();

    /// Ends the innermost load, the bar at the end of its span. True for the outermost.
    [[nodiscard]] bool close();

    bool isOpen() const { return mSequences.size() > 1; }

    /// Divides what is left of the innermost load's span by the stages' weights, none begun yet. A stage that weighs
    /// nothing takes none of it, and stages that weigh nothing together divide nothing.
    void setStages(std::vector<Stage> stages);

    /// Begins the next stage; past the last there is none to begin.
    void startStage();

    void setItems(std::size_t count, ItemBar bar);

    /// Begins the next item, of `range` steps.
    void startItem(std::size_t range);

    void setRange(std::size_t range);
    void setProgress(std::size_t value);
    void increaseProgress(std::size_t increase);

    /// Where the bar stands, from 0 to 1: never less than it was since the outermost load opened.
    float getPlace() const { return mPlace; }

    /// The label of the innermost stage that has one, or empty.
    std::string_view getStageLabel() const;

    /// The innermost load's.
    ItemCount getItems() const;

private:
    struct Sequence {
        /// The part of the bar the current stage has, or the whole load where it has no stages.
        float mBegin = 0.f;
        float mEnd = 1.f;

        /// Where the load itself ends, and where its stages began to divide it.
        float mLast = 1.f;
        float mDivided = 0.f;

        std::vector<Stage> mStages;
        std::size_t mStartedStages = 0;

        std::size_t mItemCount = 0;
        std::size_t mStartedItems = 0;
        ItemBar mItemBar = ItemBar::PerItem;

        std::size_t mRange = 0;
        std::size_t mProgress = 0;
    };

    /// Moves the bar on to where the innermost load stands.
    void advance();

    /// Never empty: the first is no load's, and takes what is reported while none is open.
    std::vector<Sequence> mSequences{ Sequence{} };

    float mPlace = 0.f;
};
} // namespace Loading
