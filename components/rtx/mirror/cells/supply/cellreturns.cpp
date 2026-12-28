#include "cellreturns.hpp"

#include <cassert>
#include <vector>

#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/mirror/cells/read/cellreader.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedgrass.hpp>

namespace Rtx
{
    namespace
    {
        template <class Prepared>
        void appendInRoom(std::vector<Prepared*>& list, const std::vector<Prepared*>& from)
        {
            assert(list.size() + from.size() <= list.capacity() && "more given back than the reader made room for");
            list.insert(list.end(), from.begin(), from.end());
        }
    }

    void CellReturns::clear()
    {
        mCells.clear();
        mGrass.clear();
        mModels.clear();
    }

    void CellReturns::makeRoom(const ReaderLent& lent)
    {
        reserveGrowing(mCells, lent.mCells);
        reserveGrowing(mGrass, lent.mGrass);
        reserveGrowing(mModels, lent.mModelHolds);
    }

    void CellReturns::append(const CellReturns& from)
    {
        appendInRoom(mCells, from.mCells);
        appendInRoom(mGrass, from.mGrass);
        appendInRoom(mModels, from.mModels);
    }

    void CellReturns::giveUnadopted(PreparedCell& cell)
    {
        mModels.insert(mModels.end(), cell.mModels.begin(), cell.mModels.end());
        mCells.push_back(&cell);
    }

    void CellReturns::giveUnadopted(PreparedGrass& grass)
    {
        mModels.insert(mModels.end(), grass.mModels.begin(), grass.mModels.end());
        mGrass.push_back(&grass);
    }
}
