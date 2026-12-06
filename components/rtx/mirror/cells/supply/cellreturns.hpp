#pragma once

#include <vector>

namespace Rtx
{
    struct PreparedCell;
    struct PreparedGrass;
    struct PreparedModel;
    struct ReaderLent;

    /// What the frame has finished with, on its way back to the reader: a cell or its groundcover, and the models
    /// either named.
    struct CellReturns
    {
        std::vector<PreparedCell*> mCells;
        std::vector<PreparedGrass*> mGrass;
        std::vector<PreparedModel*> mModels;

        bool empty() const { return mCells.empty() && mGrass.empty() && mModels.empty(); }

        /// Empties all three, keeping the room each grew.
        void clear();

        /// Room for everything `lent` counts to stand here at once, grown by doubling.
        void makeRoom(const ReaderLent& lent);

        /// Appends what `from` holds, into room `makeRoom` made: nothing here reaches the heap.
        void append(const CellReturns& from);

        /// A read nobody counted the models of goes back with every hold the reader lent it: one a band let go of
        /// before the frame adopted it, or as its read ended.
        void giveUnadopted(PreparedCell& cell);
        void giveUnadopted(PreparedGrass& grass);
    };
}
