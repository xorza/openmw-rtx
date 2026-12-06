#pragma once

#include <string>

#include <osg/Node>
#include <osg/StateSet>

#include <components/esm/refid.hpp>

#include "cellgrid.hpp"

namespace Terrain
{
    class ObjectStorage;
    class Storage;
}

namespace ContentStore
{
    class Store;
}

namespace Rtx
{
    class ContentSource;
    class GroundcoverSource;

    /// Where the world's cells are read from and what of them: the content, which worldspace of it
    /// and whether its references are read — exactly what a `CellReader` is made from, compared as
    /// one because a change to any of them is a reader that has to be built again.
    struct CellWorld
    {
        /// What the content files say stands where, or null for a world with none.
        const Terrain::ObjectStorage* mStorage = nullptr;

        /// The land the heights and the blend maps are read off.
        Terrain::Storage* mGround = nullptr;

        /// The loader the models and the images come out of.
        ContentSource* mContent = nullptr;

        /// The world's groundcover, or null where it has none: `[Groundcover] enabled` off, or a
        /// worldspace other than the default one, which is the only one upstream grows grass in.
        GroundcoverSource* mGroundcover = nullptr;

        ESM::RefId mWorldspace;

        /// The worldspace's own grid, which every ring measures its cells by — the width the land
        /// is read at (`Terrain::Storage::getCellWorldSize`).
        CellGrid mGrid{};

        /// Which nodes a walk of a template may descend into — the frame walk's own.
        osg::Node::NodeMask mMask = ~0u;

        /// The state set every reference stands under: the world walk's root's, which `SceneExtractor::extractWorld`
        /// holds a reference root to, or null for none. The first link of every chain the reader reads
        /// (`TemplateWalk`), so a part is described and keyed as the walk finds its clone. Read on the reader's thread:
        /// the game states it once and never writes it after.
        const osg::StateSet* mAbove = nullptr;

        /// Whether each cell's references are read at all: off is the A/B `--distant-statics=false`
        /// is, and the ground and the lamps are read either way. Part of what is read, so a change
        /// is a reader built again and every cell read again, as any other change here is.
        bool mStatics = true;

        /// The process's content store, or null for none: what the reader's passes find their
        /// outputs in and keep them in (`ContentStore::Store`).
        ContentStore::Store* mStore = nullptr;

        /// Whether there is enough here to read anything at all.
        bool isReadable() const { return mStorage != nullptr && mGround != nullptr && mContent != nullptr; }

        bool operator==(const CellWorld& other) const = default;
    };

    /// Which fields of a world moved from `from` to `to`, named and comma-separated in their order: what a reader made
    /// again says it was made again for.
    std::string describeChange(const CellWorld& from, const CellWorld& to);
}
