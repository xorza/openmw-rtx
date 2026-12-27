#pragma once

#include <vector>

#include <osg/Vec2i>

#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/preprocess/passkit/contentstats.hpp>
#include <components/rtx/scene/refusal.hpp>

#include "preparedcell.hpp"

namespace Rtx
{
    struct PreparedModel;

    /// What a thread hands the frame for one cell's groundcover: a reference a plant, and the
    /// models they name, read as groundcover. **Apart from the cell**, because grass stands near the
    /// eye alone while a cell stands across the whole reach: a cell read again for its grass would
    /// take its ground away until it was back. Owned by the reader and lent to the frame, as a cell is.
    struct PreparedGrass : Lent
    {
        osg::Vec2i mCell;

        /// Every model the references name, once each.
        std::vector<PreparedModel*> mModels;

        std::vector<PreparedRef> mRefs;

        /// The models this renderer cannot take, which only the frame's thread reports.
        std::vector<Refusal> mRefusals;

        /// What reading the grass computed from the content on the reader's thread.
        ContentStats mPreprocessed;

        void reuse() { reuseKeeping(*this, &PreparedGrass::mModels, &PreparedGrass::mRefs, &PreparedGrass::mRefusals); }
    };
}
