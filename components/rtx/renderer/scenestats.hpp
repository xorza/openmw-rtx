#pragma once

#include <cstdint>

#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/scene/mesh.hpp>

#include "structuretightness.hpp"

namespace Rtx
{
    /// What a backend reports about the scene it took. The harness's summary line, as a struct.
    struct SceneStats
    {
        InstanceCounts mInstances;

        /// How many instance slots the scene holds, placed or not: every one it ever handed out,
        /// since a dropped placement keeps its slot for its return. What the placed ones are
        /// packed out of before the top level is built.
        std::uint32_t mInstanceSlots = 0;

        /// What the renderer holds in acceleration structures and in scene tables: what a video
        /// memory budget is spent against, at the high-water mark, because an allocator gives a
        /// block back only when it empties whole.
        std::uint64_t mStructureBytes = 0;

        /// What the structures occupy inside that; a structure copied tight gives its loose room back.
        std::uint64_t mStructureLiveBytes = 0;

        std::uint64_t mTableBytes = 0;

        /// What the device's vertex attributes and indices take, in whole blocks: as far as the host's runs reach,
        /// the meshes placed, the meshes that rest and the holes the freed ones left (`ContentMemory`).
        std::uint64_t mGeometryBytes = 0;

        /// What the structures are worked in beside the two above: the rows, their packing, the
        /// poses and the builds' scratch, which the device holds for the scene as surely.
        std::uint64_t mWorkBytes = 0;

        /// What the structures answered for and not yet copied tight would come to, or nought where
        /// the device would not say: the difference from `mStructureBytes` is what compacting gives.
        std::uint64_t mCompactableBytes = 0;
        std::uint64_t mCompactableNowBytes = 0;

        /// What every structure answered so far came to tight against as first built, by its triangles.
        StructureTightness mTightness{};

        /// What the structures moved out of a block to give it back have come to since the scene was made: what the
        /// device's memory past its budget has cost in copies.
        std::uint64_t mStructureMovedBytes = 0;

        /// The same of the textures moved out of a block to give it back.
        std::uint64_t mTextureMovedBytes = 0;

        /// How many refitted structures the rota has built whole again since the scene was made. A
        /// refit keeps a structure's shape as its placements move and so loses its quality, which a
        /// rebuild on a rota wins back; how often is the backend's.
        std::uint64_t mRebuilt = 0;

        /// Every texture the renderer holds and what those come to, from one walk of the array, so
        /// the two cannot disagree about which slots they counted.
        std::uint32_t mTextureCount = 0;
        std::uint64_t mTextureBytes = 0;
        TextureSourceBytes mTextureBytesBySource;

        /// How many of those stand smaller than their files: held to a smaller side where the
        /// device had no room for them as the files are, or past the side it takes.
        std::uint32_t mReducedTextureCount = 0;
    };
}
