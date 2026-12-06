#include "cellsupply.hpp"

#include <cassert>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include <components/crashcatcher/crashnote.hpp>
#include <components/rtx/common/scratch.hpp>

#include "cellreader.hpp"
#include "prepared.hpp"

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

    CellSupply::CellSupply() = default;

    CellSupply::~CellSupply() = default;

    void CellSupply::follow(const CellWorld& world)
    {
        mOnFrame.check();

        // The thread reads the storages and the content without the lock, which is sound only
        // because it is stopped and joined here before any is replaced — and before the reader that
        // holds them goes. Nothing is given back: what the frame held dies with the reader.
        mWorker = std::jthread();

        mTable.clear();
        mReturned.clear();
        mReturning.clear();
        mRecycling.clear();
        mPicked.reset();
        mMeasured = ReaderMemory{};
        mReader.reset();

        mWorld = world;

        if (!mWorld.isReadable())
            return;

        mReader = std::make_unique<CellReader>(mWorld);
        mWorker = Platform::startThread("cell reader", [this](const std::stop_token& stop) { work(stop); });
    }

    void CellSupply::retarget(const CellTarget& target, CellsDropped& dropped)
    {
        mOnFrame.check();

        mMonitor.give([&] {
            mTable.retarget(target, mReturning, dropped);
            return true;
        });
    }

    void CellSupply::withdraw()
    {
        mOnFrame.check();

        mMonitor.under([&] { mTable.withdraw(); });
    }

    void CellSupply::awaitOwed(const ReadKind kind, const CellTarget& target)
    {
        mOnFrame.check();

        // The records stay where they stand through the wait: only the frame orders or erases them.
        const std::optional<std::size_t> owed = mMonitor.under([&] { return mTable.findOwed(kind, target); });
        if (owed.has_value())
            mMonitor.await([&] { return mTable.isRead(*owed, kind); });
    }

    bool CellSupply::awaitFiledFor(const std::chrono::milliseconds patience)
    {
        mOnFrame.check();

        return mMonitor.awaitFor(patience, [&] { return mTable.hasRead(); }) == Misc::Monitor::Awaited::Ready;
    }

    void CellSupply::collectFiled(std::vector<PreparedCell*>& cells, std::vector<PreparedGrass*>& grass)
    {
        mOnFrame.check();

        mMonitor.under([&] { mTable.collectFiled(cells, grass); });
    }

    PreparedCell* CellSupply::adoptCell()
    {
        mOnFrame.check();

        PreparedCell* adopted = nullptr;
        mMonitor.give([&] {
            adopted = mTable.adoptCell();
            return adopted != nullptr;
        });
        return adopted;
    }

    PreparedGrass* CellSupply::adoptGrass()
    {
        mOnFrame.check();

        PreparedGrass* adopted = nullptr;
        mMonitor.give([&] {
            adopted = mTable.adoptGrass();
            return adopted != nullptr;
        });
        return adopted;
    }

    std::size_t CellSupply::countStood(const ReadKind kind)
    {
        mOnFrame.check();

        return mMonitor.under([&] { return mTable.countStood(kind); });
    }

    void CellSupply::publish()
    {
        mOnFrame.check();

        if (mReturning.empty())
            return;

        // **Appended into room the reader made when it lent it** (`file`): a publish copies pointers and reaches the
        // heap for none, however many publishes the reader has yet to take.
        mMonitor.give([&] {
            mReturned.append(mReturning);
            return true;
        });
        mReturning.clear();
    }

    ReaderMemory CellSupply::getReaderMemory()
    {
        mOnFrame.check();

        return mMonitor.under([&] { return mMeasured; });
    }

    void CellSupply::recycle()
    {
        for (PreparedCell* cell : mRecycling.mCells)
            mReader->giveBack(*cell);

        for (PreparedGrass* grass : mRecycling.mGrass)
            mReader->giveBack(*grass);

        for (PreparedModel* model : mRecycling.mModels)
            mReader->giveBack(*model);

        mRecycling.clear();
    }

    void CellSupply::work(const std::stop_token& stop)
    {
        mMonitor.serve(
            stop, [&] { return !mReturned.empty() || mTable.canPick(); },
            [&] {
                assert(mRecycling.empty() && "a turn begun with the last turn's returns not put away");
                std::swap(mRecycling, mReturned);
                mPicked = mTable.pick();
            },
            [&](const std::stop_token& turn) {
                recycle();
                if (mPicked.has_value())
                    read(*mPicked, turn);
            });
    }

    template <class Prepared>
    void CellSupply::file(const CellPick& pick, Prepared& made, const std::stop_token& stop)
    {
        if (stop.stop_requested())
            return;
        const ReaderMemory measured = mReader->measure();

        // **Room for everything lent to come back, made before the frame can see the read**: in the list the frame
        // appends to and in the one that changes places with it at the next turn. The first grows under the lock,
        // on this thread, and only where what is lent has doubled.
        const ReaderLent lent = mReader->getLent();
        mRecycling.makeRoom(lent);
        bool filed = false;
        mMonitor.hand([&] {
            mReturned.makeRoom(lent);
            filed = mTable.file(pick, made);
            mMeasured = measured;
        });
        if (filed)
            return;

        // What a band let go of while it was in hand goes back as the frame's own returns do, every hold the reader
        // lent it with it, and is never handed.
        mRecycling.giveUnadopted(made);
        recycle();
    }

    void CellSupply::read(const CellPick& pick, const std::stop_token& stop)
    {
        if (pick.mKind == ReadKind::Grass)
        {
            const Crash::NoteScope noted("reading the groundcover of the cell {}, {}", pick.mCell.x(), pick.mCell.y());
            file(pick, mReader->readGrass(pick.mCell, stop), stop);
            return;
        }

        const Crash::NoteScope noted("reading the cell {}, {}", pick.mCell.x(), pick.mCell.y());
        file(pick, mReader->read(pick.mCell, stop), stop);
    }
}
