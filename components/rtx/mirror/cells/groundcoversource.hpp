#pragma once

#include <memory>
#include <vector>

#include <osg/Vec2i>

#include <components/esm/refid.hpp>
#include <components/terrain/objectstorage.hpp>
#include <components/terrain/pagedcellref.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    /// Where the world's groundcover is read from: the references the files `groundcover=` names
    /// place in each exterior cell, after the density rule, and the model each record names. An
    /// interface, as `ContentSource` is, so a ring can be handed grass by a test that has no files.
    /// The game answers out of `MWWorld::GroundcoverStore` (`MWRender::TracedGroundcover`).
    class GroundcoverSource
    {
    public:
        virtual ~GroundcoverSource() = default;

        /// What one reader keeps from one cell to the next, the readers and buffers `collect` reads with, as
        /// `Terrain::ObjectStorage::makeCollector` makes a reader's: the source holds nothing of a read, so the
        /// frame that owns it and the thread that reads through it share no state.
        virtual std::unique_ptr<Terrain::RefCollector> makeCollector() const = 0;

        /// Appends the references of the exterior cell at `cell` the density keeps, in the order of
        /// their numbers, read with the `collector` the caller had made.
        virtual void collect(const osg::Vec2i& cell, Terrain::RefCollector& collector,
            std::vector<Terrain::PagedCellRef>& into) const = 0;

        /// The model `record` names, empty where it names none. The reader thread's as well.
        virtual VFS::Path::NormalizedView modelOf(const ESM::RefId& record) const = 0;

        /// Whether the lamps light a plant — `[Groundcover] point lighting`.
        virtual bool lampLit() const = 0;
    };
}
