#include "celltable.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <variant>
#include <vector>

#include <components/crashcatcher/crash.hpp>
#include <components/rtx/containers/scratch.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedgrass.hpp>

#include "cellreturns.hpp"

namespace Rtx
{
    namespace
    {
        /// The order a band's cells are read and adopted in: the eye's band, a predicted band's, the kept ring, each
        /// nearest first, then a fixed order among equals, so two runs from one eye take one order.
        bool nearer(const CellRecord& left, const CellRecord& right)
        {
            if (left.mRank != right.mRank)
                return left.mRank < right.mRank;
            if (left.mAway != right.mAway)
                return left.mAway < right.mAway;
            return left.mCell < right.mCell;
        }

        /// Whether a band wants the read and the frame has yet to adopt it: every read `relax` leaves but one in hand
        /// for no band.
        template <class Prepared>
        bool isOwed(const CellStage<Prepared>& stage)
        {
            if (const auto* const reading = std::get_if<Reading>(&stage))
                return reading->mWanted;
            return std::holds_alternative<Wanted>(stage) || std::holds_alternative<Read<Prepared>>(stage);
        }

        /// The stage after the bands moved. **No read is one a band does not want**: outside its band a read not begun
        /// is withdrawn, one in hand is marked to go back as it ends, and one read and waiting goes back now. Kept
        /// past the band, each was adopted or not by whether the reader had filed it when the band moved, which is
        /// the reader's clock and no rule. A cell the frame adopted stays while the kept ring holds it.
        template <class Prepared>
        void relax(CellStage<Prepared>& stage, const bool inBand, const bool inKept, CellReturns& back,
            std::vector<Prepared*>& dropped)
        {
            if (std::holds_alternative<Wanted>(stage))
            {
                if (!inBand)
                    stage = Unwanted{};
                return;
            }
            if (auto* const reading = std::get_if<Reading>(&stage))
            {
                reading->mWanted = inBand;
                return;
            }
            if (auto* const read = std::get_if<Read<Prepared>>(&stage))
            {
                if (inBand)
                    return;
                if (read->mKnown)
                    dropped.push_back(read->mPrepared);
                else
                    back.giveUnadopted(*read->mPrepared);
                stage = Unwanted{};
                return;
            }
            if (std::holds_alternative<Adopted>(stage) && !inKept)
                stage = Unwanted{};
        }

        template <class Prepared>
        void want(CellStage<Prepared>& stage)
        {
            if (std::holds_alternative<Unwanted>(stage))
                stage = Wanted{};
        }

        /// The nearest wanted read of the kind `stageOf` names that the reader may begin: before every read of its
        /// kind still waiting, or anywhere while fewer than the bound wait.
        template <class Prepared>
        std::optional<std::size_t> findAdmissible(const std::vector<CellRecord>& records,
            CellStage<Prepared> CellRecord::* stageOf, const std::size_t waiting)
        {
            for (std::size_t at = 0; at < records.size(); ++at)
            {
                const CellStage<Prepared>& stage = records[at].*stageOf;
                if (std::holds_alternative<Read<Prepared>>(stage))
                {
                    if (waiting >= CellTable::sReadAheadMost)
                        return std::nullopt;
                    continue;
                }
                if (std::holds_alternative<Wanted>(stage))
                    return at;
            }
            return std::nullopt;
        }

        std::size_t countWaiting(const std::vector<CellRecord>& records)
        {
            return static_cast<std::size_t>(std::ranges::count_if(records, [](const CellRecord& record) {
                return std::holds_alternative<Read<PreparedCell>>(record.mCellStage);
            }) + std::ranges::count_if(records, [](const CellRecord& record) {
                return std::holds_alternative<Read<PreparedGrass>>(record.mGrassStage);
            }));
        }

        template <class Prepared>
        bool fileAs(std::vector<CellRecord>& records, CellStage<Prepared> CellRecord::* stageOf, const osg::Vec2i& cell,
            Prepared& read)
        {
            // A record in hand is never erased, since only one no read holds is.
            const auto record
                = std::ranges::find_if(records, [&](const CellRecord& each) { return each.mCell == cell; });
            Crash::contract(record != records.end(), "a read filed whose record went");
            CellStage<Prepared>& stage = (*record).*stageOf;
            const auto* const reading = std::get_if<Reading>(&stage);
            Crash::contract(reading != nullptr, "a read filed that was not in hand");

            if (!reading->mWanted)
            {
                stage = Unwanted{};
                return false;
            }
            stage = Read<Prepared>{ .mPrepared = &read, .mKnown = false };
            return true;
        }

        template <class Prepared>
        Prepared* adoptFirst(std::vector<CellRecord>& records, CellStage<Prepared> CellRecord::* stageOf)
        {
            for (CellRecord& record : records)
            {
                const auto* const read = std::get_if<Read<Prepared>>(&(record.*stageOf));
                if (read == nullptr || !read->mKnown)
                    continue;
                Prepared* const prepared = read->mPrepared;
                record.*stageOf = Adopted{};
                return prepared;
            }
            return nullptr;
        }

        template <class Prepared>
        void collectAs(
            std::vector<CellRecord>& records, CellStage<Prepared> CellRecord::* stageOf, std::vector<Prepared*>& into)
        {
            for (CellRecord& record : records)
                if (auto* const read = std::get_if<Read<Prepared>>(&(record.*stageOf));
                    read != nullptr && !read->mKnown)
                {
                    read->mKnown = true;
                    into.push_back(read->mPrepared);
                }
        }
    }

    void CellTarget::predict(const std::span<const osg::Vec3f> centres)
    {
        const auto away = [&](const osg::Vec3f& centre) {
            const float x = centre.x() - mEye.x();
            const float y = centre.y() - mEye.y();
            return x * x + y * y;
        };
        mPredicted = {};
        mPredictedCount = 0;
        for (const osg::Vec3f& centre : centres)
        {
            std::size_t at = mPredictedCount;
            while (at > 0 && away(centre) < away(mPredicted[at - 1]))
                --at;
            if (at == sCentresMost)
                continue;
            mPredictedCount = static_cast<std::uint8_t>(std::min<std::size_t>(mPredictedCount + 1, sCentresMost));
            for (std::size_t moved = mPredictedCount - 1; moved > at; --moved)
                mPredicted[moved] = mPredicted[moved - 1];
            mPredicted[at] = centre;
        }
    }

    bool CellTarget::nearEye(const osg::Vec2i& cell, const float radius) const
    {
        return radius > 0.0f && mGrid.withinReach(cell, mEye, radius);
    }

    bool CellTarget::within(const osg::Vec2i& cell, const float radius) const
    {
        return nearEye(cell, radius)
            || (radius > 0.0f && std::ranges::any_of(predicted(), [&](const osg::Vec3f& centre) {
                   return mGrid.withinReach(cell, centre, radius);
               }));
    }

    void CellTable::retarget(const CellTarget& target, CellReturns& back, CellsDropped& dropped)
    {
        const CellGrid& grid = target.mGrid;
        for (CellRecord& record : mRecords)
        {
            relax(record.mCellStage, target.wants(record.mCell), target.keeps(record.mCell), back, dropped.mCells);
            relax(record.mGrassStage, target.wantsGrass(record.mCell), target.keepsGrass(record.mCell), back,
                dropped.mGrass);
        }
        std::erase_if(mRecords, [](const CellRecord& record) {
            return std::holds_alternative<Unwanted>(record.mCellStage)
                && std::holds_alternative<Unwanted>(record.mGrassStage);
        });

        // By the cell, so each of the bands' cells finds its record in a search; a cell two bands hold is fresh once.
        const auto byCell = [](const CellRecord& left, const CellRecord& right) { return left.mCell < right.mCell; };
        std::ranges::sort(mRecords, byCell);
        mFresh.clear();
        const auto meet = [&](const osg::Vec2i& cell) {
            const bool wanted = target.wants(cell);
            const bool grass = target.wantsGrass(cell);
            const auto record = std::lower_bound(mRecords.begin(), mRecords.end(), cell,
                [](const CellRecord& held, const osg::Vec2i& asked) { return held.mCell < asked; });
            if (record != mRecords.end() && record->mCell == cell)
            {
                if (wanted)
                    want(record->mCellStage);
                if (grass)
                    want(record->mGrassStage);
                return;
            }
            mFresh.push_back(CellRecord{
                .mCell = cell,
                .mCellStage = wanted ? CellStage<PreparedCell>(Wanted{}) : CellStage<PreparedCell>(Unwanted{}),
                .mGrassStage = grass ? CellStage<PreparedGrass>(Wanted{}) : CellStage<PreparedGrass>(Unwanted{}),
            });
        };
        const float widest = std::max(target.mBand, target.mGrassBand);
        if (widest > 0.0f)
            grid.forEachCellWithin(target.mEye, widest, meet);
        if (target.mBand > 0.0f)
            for (const osg::Vec3f& centre : target.predicted())
                grid.forEachCellWithin(centre, target.mBand, meet);
        std::ranges::sort(mFresh, byCell);
        const auto repeated = std::ranges::unique(
            mFresh, [](const CellRecord& left, const CellRecord& right) { return left.mCell == right.mCell; });
        mFresh.erase(repeated.begin(), repeated.end());
        mRecords.insert(mRecords.end(), mFresh.begin(), mFresh.end());

        for (CellRecord& record : mRecords)
        {
            const bool eyeBand = target.nearEye(record.mCell, target.mBand);
            const bool predictedBand = !eyeBand && target.wants(record.mCell);
            float away = grid.distanceSquaredTo(record.mCell, target.mEye);
            if (predictedBand)
                for (const osg::Vec3f& centre : target.predicted())
                    away = std::min(away, grid.distanceSquaredTo(record.mCell, centre));
            record.mRank = eyeBand ? 0 : predictedBand ? 1 : 2;
            record.mAway = away;
        }
        std::ranges::sort(mRecords, nearer);
    }

    void CellTable::withdraw()
    {
        for (CellRecord& record : mRecords)
        {
            if (std::holds_alternative<Wanted>(record.mCellStage))
                record.mCellStage = Unwanted{};
            if (std::holds_alternative<Wanted>(record.mGrassStage))
                record.mGrassStage = Unwanted{};
        }
    }

    std::optional<CellPick> CellTable::pick()
    {
        // The groundcover first: the cells around the eye, where a plant missing is seen at once.
        const std::size_t waiting = countWaiting(mRecords);
        if (const std::optional<std::size_t> grass = findAdmissible(mRecords, &CellRecord::mGrassStage, waiting))
        {
            mRecords[*grass].mGrassStage = Reading{};
            return CellPick{ .mCell = mRecords[*grass].mCell, .mKind = ReadKind::Grass };
        }
        if (const std::optional<std::size_t> cell = findAdmissible(mRecords, &CellRecord::mCellStage, waiting))
        {
            mRecords[*cell].mCellStage = Reading{};
            return CellPick{ .mCell = mRecords[*cell].mCell, .mKind = ReadKind::Cell };
        }
        return std::nullopt;
    }

    bool CellTable::canPick() const
    {
        const std::size_t waiting = countWaiting(mRecords);
        return findAdmissible(mRecords, &CellRecord::mGrassStage, waiting).has_value()
            || findAdmissible(mRecords, &CellRecord::mCellStage, waiting).has_value();
    }

    bool CellTable::file(const CellPick& pick, PreparedCell& read)
    {
        assert(pick.mKind == ReadKind::Cell && "a cell's read filed as its groundcover's");
        return fileAs(mRecords, &CellRecord::mCellStage, pick.mCell, read);
    }

    bool CellTable::file(const CellPick& pick, PreparedGrass& read)
    {
        assert(pick.mKind == ReadKind::Grass && "a cell's groundcover filed as its read");
        return fileAs(mRecords, &CellRecord::mGrassStage, pick.mCell, read);
    }

    void CellTable::collectFiled(std::vector<PreparedCell*>& cells, std::vector<PreparedGrass*>& grass)
    {
        // **Room for every record's read first**: how many the reader filed since the last collect is its clock's,
        // and a list grown by that count reached the heap on a walk no state told from the one before.
        reserveGrowing(cells, cells.size() + mRecords.size());
        reserveGrowing(grass, grass.size() + mRecords.size());
        collectAs(mRecords, &CellRecord::mCellStage, cells);
        collectAs(mRecords, &CellRecord::mGrassStage, grass);
    }

    PreparedCell* CellTable::adoptCell()
    {
        return adoptFirst(mRecords, &CellRecord::mCellStage);
    }

    PreparedGrass* CellTable::adoptGrass()
    {
        return adoptFirst(mRecords, &CellRecord::mGrassStage);
    }

    std::optional<std::size_t> CellTable::findOwed(const ReadKind kind) const
    {
        const auto owed = std::ranges::find_if(mRecords, [&](const CellRecord& record) {
            return kind == ReadKind::Cell ? isOwed(record.mCellStage) : isOwed(record.mGrassStage);
        });
        return owed == mRecords.end() ? std::nullopt : std::optional(static_cast<std::size_t>(owed - mRecords.begin()));
    }

    bool CellTable::isRead(const std::size_t at, const ReadKind kind) const
    {
        const CellRecord& record = mRecords[at];
        return kind == ReadKind::Cell ? std::holds_alternative<Read<PreparedCell>>(record.mCellStage)
                                      : std::holds_alternative<Read<PreparedGrass>>(record.mGrassStage);
    }

    bool CellTable::hasRead() const
    {
        return std::ranges::any_of(mRecords, [](const CellRecord& record) {
            return std::holds_alternative<Read<PreparedCell>>(record.mCellStage)
                || std::holds_alternative<Read<PreparedGrass>>(record.mGrassStage);
        });
    }

    std::size_t CellTable::countStood(const ReadKind kind) const
    {
        return static_cast<std::size_t>(std::ranges::count_if(mRecords, [&](const CellRecord& record) {
            return kind == ReadKind::Cell ? std::holds_alternative<Adopted>(record.mCellStage)
                                          : std::holds_alternative<Adopted>(record.mGrassStage);
        }));
    }
}
