#pragma once

#include <memory>
#include <vector>

#include <boost/container/flat_map.hpp>
#include <glm/vec2.hpp>

#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/esm3/refnum.hpp>
#include <components/rtx/mirror/cells/read/groundcoversource.hpp>
#include <components/terrain/objectstorage.hpp>
#include <components/terrain/pagedcellref.hpp>
#include <components/toutf8/toutf8.hpp>
#include <components/vfs/pathutil.hpp>

namespace Disk {
class FileSystem;
}

namespace MWWorld {
class GroundcoverStore;
}

namespace MWRender {
/// The world's groundcover as the ray tracer's ring reads it: the references the groundcover
/// files place in an exterior cell, kept by the rasterizer's density rule (`DensityCalculator`)
/// and reduced over the files as its chunk reduces them, and the model `GroundcoverStore` names
/// for each record.
///
/// Read per cell where the rasterizer reads per chunk: its chunk resets the density at every cell, so a
/// cell keeps the same plants under any chunk that covers it.
class TracedGroundcover final : public Rtx::GroundcoverSource {
public:
    /// @param density `[Groundcover] density`.
    /// @param lampLit `[Groundcover] point lighting`.
    TracedGroundcover(Disk::FileSystem& disk, const MWWorld::GroundcoverStore& store, float density, bool lampLit);

    std::unique_ptr<Terrain::RefCollector> makeCollector() const override;

    void collect(
        const glm::ivec2& cell,
        Terrain::RefCollector& collector,
        std::vector<Terrain::PagedCellRef>& into
    ) const override;

    VFS::Path::NormalizedView modelOf(const ESM::RefId& record) const override;

    bool lampLit() const override { return mLampLit; }

private:
    /// What one reader reads the cells with.
    struct Collector final : Terrain::RefCollector {
        Collector(Disk::FileSystem& disk, const ToUTF8::FromType encoding)
            : mEncoder(encoding)
            , mReaders(disk) {}

        /// Before the readers, which keep a pointer to it.
        ToUTF8::Utf8Encoder mEncoder;

        /// The files stay open from one cell to the next.
        ESM::ReadersCache mReaders;

        // Refilled per cell.
        ESM::Cell mCell;
        ESM::CellRef mRef;

        /// What the files said last of each reference of the cell, in the order of their numbers,
        /// which is the order the rasterizer's map hands them on in. Refilled per cell.
        boost::container::flat_map<ESM::RefNum, Terrain::PagedCellRef> mKept;
    };

    Disk::FileSystem& mDisk;
    const MWWorld::GroundcoverStore& mStore;
    float mDensity;
    bool mLampLit;
};
} // namespace MWRender
