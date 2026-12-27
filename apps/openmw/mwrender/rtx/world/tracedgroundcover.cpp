#include "tracedgroundcover.hpp"

#include <cassert>
#include <cstddef>
#include <exception>

#include <apps/openmw/mwrender/groundcoverdensity.hpp>
#include <apps/openmw/mwworld/groundcoverstore.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm3/esmreader.hpp>

namespace MWRender
{
    TracedGroundcover::TracedGroundcover(
        const MWWorld::GroundcoverStore& store, const float density, const bool lampLit)
        : mStore(store)
        , mDensity(density)
        , mLampLit(lampLit)
    {
    }

    std::unique_ptr<Terrain::RefCollector> TracedGroundcover::makeCollector() const
    {
        return std::make_unique<Collector>();
    }

    void TracedGroundcover::collect(
        const osg::Vec2i& cell, Terrain::RefCollector& collector, std::vector<Terrain::PagedCellRef>& into) const
    {
        if (mDensity <= 0.0f)
            return;

        assert(dynamic_cast<Collector*>(&collector) != nullptr && "a collector another source made");
        auto& reading = static_cast<Collector&>(collector);

        // `Cell::blank` leaves the list of files alone, and the store assigns one only for a cell
        // a file lists: a cell no file lists read after one that some do read the files of the
        // last.
        reading.mCell.mContextList.clear();
        mStore.initCell(reading.mCell, cell.x(), cell.y());
        reading.mKept.clear();

        DensityCalculator density(mDensity);
        for (std::size_t at = 0; at < reading.mCell.mContextList.size(); ++at)
        {
            // A file this cannot read is the files' to answer for, and the cell keeps what the
            // others said, as the paging's walk of the same files keeps it.
            try
            {
                const ESM::ReadersCache::BusyItem reader
                    = reading.mReaders.get(static_cast<std::size_t>(reading.mCell.mContextList[at].index));
                reading.mCell.restore(*reader, at);

                bool deleted = false;
                while (ESM::Cell::getNextRef(*reader, reading.mRef, deleted))
                {
                    const auto said = reading.mKept.lower_bound(reading.mRef.mRefNum);
                    const bool known = said != reading.mKept.end() && said->first == reading.mRef.mRefNum;

                    // Counted only where the reference is not kept already: a later file that moves
                    // a plant does not take another's turn.
                    if (deleted || (!known && !density.isInstanceEnabled()))
                    {
                        if (known)
                            reading.mKept.erase(said);
                        continue;
                    }

                    const Terrain::PagedCellRef ref{
                        .mRefId = reading.mRef.mRefID,
                        .mRefNum = reading.mRef.mRefNum,
                        .mPosition = reading.mRef.mPos.asVec3(),
                        .mRotation = reading.mRef.mPos.asRotationVec3(),
                        .mScale = osg::Vec3f(reading.mRef.mScale, reading.mRef.mScale, reading.mRef.mScale),
                    };
                    if (known)
                        said->second = ref;
                    else
                        reading.mKept.emplace_hint(said, reading.mRef.mRefNum, ref);
                }
            }
            catch (const std::exception& e)
            {
                Log(Debug::Warning) << "Failed to collect the groundcover of the cell (" << cell.x() << ", " << cell.y()
                                    << "): " << e.what();
            }
        }

        for (const auto& [refNum, ref] : reading.mKept)
            into.push_back(ref);
    }

    VFS::Path::NormalizedView TracedGroundcover::modelOf(const ESM::RefId& record) const
    {
        return mStore.getGroundcoverModel(record);
    }
}
