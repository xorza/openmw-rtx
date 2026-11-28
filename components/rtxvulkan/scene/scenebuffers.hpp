#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <osg/Vec2f>
#include <osg/Vec3f>
#include <vulkan/vulkan_core.h>

#include <components/rtx/common/index.hpp>
#include <components/rtx/common/rowvector.hpp>
#include <components/rtx/common/slots.hpp>
#include <components/rtx/scene/instancerecord.hpp>
#include <components/rtx/scene/lightgrid.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/sceneroom.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/memory/batch.hpp>
#include <components/rtxvulkan/device/memory/blockedbuffer.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/frameslots.hpp>
#include <components/rtxvulkan/device/memory/growablebuffer.hpp>
#include <components/rtxvulkan/device/memory/joinedblocks.hpp>
#include <components/rtxvulkan/device/memory/slottable.hpp>
#include <components/rtxvulkan/device/memory/uploads.hpp>

#include "spritesource.hpp"

namespace Rtx
{
    /// A row of the device's table of the units' transforms (`Shaders::GpuUnitTransforms`).
    using UnitTransformIndex = RowIndex<struct UnitTransformRows>;

    class Device;
    class GpuTimer;
    class SceneDesc;

    /// The tables a shader reads at a hit: the attributes, and the mesh, instance and material
    /// tables to find them through, and the static positions a hit reads its corners from, which the
    /// static structures are built over.
    class SceneBuffers
    {
    public:
        /// @param everyMesh every mesh slot the scene holds, `DeviceScene::mEveryMesh`.
        /// @param slots how many frames may be tracing this scene at once.
        /// @param room the instance, mesh and material rows every copy is made with room for, the
        ///        instance rows as the top level's are (`SceneAcceleration`).
        SceneBuffers(const Device& device, Batch& batch, const SceneDesc& scene, std::span<const MeshIndex> everyMesh,
            RowSpan<const InstanceRecord, PlacementIndex> records, std::uint32_t slots, const SceneRoom& room);

        /// Takes in the attributes of the meshes the scene says arrived, and the layer and mask
        /// runs that arrived with them. The blocks are appended to rather than replaced, and a
        /// departure needs nothing here. Through `batch`, with frames in flight: a run an arrival
        /// was given may be one a departed material held, which a frame can still be reading. Ends
        /// in the barrier whatever reads them needs.
        void extend(Batch& batch, const SceneDesc& scene);

        /// Rewrites what a moving world changes — where things are and what is lit — leaving what
        /// it is made of alone: rebuilding all of it is tens of milliseconds on a nine-by-nine
        /// region. Those tables are host-written, so this is a write through `uploads`. Into
        /// `slot`'s copy of every table a frame writes, whose fence the caller waited; `SlotTable`
        /// and `SlotBlocks` keep each copy's account of what it is owed. `scene` must be the one
        /// the constructor was given, and `records` the rows the acceleration structure was placed
        /// with, so the motion transform a shader reads and the one an instance was placed with
        /// come out of the same arithmetic.
        ///
        /// @param changed the slots `updateInstanceRecords` wrote, which is the one list the rows
        ///        are driven by.
        void place(const SceneDesc& scene, RowSpan<const InstanceRecord, PlacementIndex> records,
            std::span<const PlacementIndex> changed, FrameSlot slot, Uploads& uploads);

        /// Waits until nothing on the queue reads `slot`'s copy of any table `place` writes, ahead
        /// of the placement that writes it. Each copy carries its own stamp, so this waits for the
        /// submit that last read the copy whatever carried it — a frame's trace or a picture's.
        void finishReads(FrameSlot slot) const;

        /// The sprites `slot`'s copy holds and the emitters that placed them, for the bin a trace
        /// records against them (`SpriteBin::record`).
        SpriteSource describeSprites(FrameSlot slot) const;

        /// Where the lamps were binned, for the frame's block the pass writes: its geometry rides
        /// there, beside the sea's, and only the lists it made are tables.
        const LightGrid& getLightGrid() const { return mLightGrid; }

        /// The static meshes' positions, which their structures are built over and their hits read.
        const BlockedBuffer& getPositions() const { return mPositions; }

        /// A deforming mesh's normals, for the pass that writes its pose into them.
        /// Their account is not what drives that pass — the positions' is, and one dispatch writes
        /// both — so nothing here is owed by a pose.
        BlockedBuffer& getPosedNormals() { return mNormals.getOwn().at(FrameSlot{}); }

        /// Its tangents, which the same dispatch poses beside the normals.
        BlockedBuffer& getPosedTangents() { return mTangents.getOwn().at(FrameSlot{}); }

        /// Where every table this owns is, for the frame's block: those of `GpuTables` that are
        /// the scene's, with `slot`'s copy wherever a table has one per frame in flight. Addresses
        /// and never handles, because a shader constructs a reference from the block and reads; for
        /// the vertex attributes a table of addresses, one per block (`BlockedBuffer`). The
        /// blue-noise tile, the index blocks and the sprite bin's two are not the scene's and write
        /// their own.
        void describeTables(FrameSlot slot, Shaders::GpuTables& into) const;

        /// What the tables take, the vertex attributes left out, and what those take (`SceneStats::mGeometryBytes`).
        VkDeviceSize getBytes() const;
        VkDeviceSize getGeometryBytes() const;

    private:
        /// What a frame writes, once per frame in flight: whole, but for the light list. What is
        /// written by the row keeps its own account: `mInstanceTable`, `mMaterialTable`,
        /// and a body's normals and tangents.
        struct Tables
        {
            explicit Tables(const Device& device);

            GrowableBuffer mLights;

            /// The light grid, written by the cell: the cells the grid rewrote since this copy last
            /// took them, each row and its two runs — `Rtx::LightGrid::getCells` says why. Whole
            /// where the grid was made again or either buffer was.
            GrowableBuffer mLightCells;
            GrowableBuffer mLightList;
            RowDebt<LightCellIndex> mLightCellsOwed;

            /// The sprites as the scene placed them, unshaded: what a trace's `SpriteBin` copies
            /// and shades for its own sun. Never read by a shader directly.
            GrowableBuffer mSprites;
            GrowableBuffer mEmitters;

            /// Where each medium and additive instance can be met, `PlacementTable::describePresences`,
            /// which the bin puts into the screen's tiles beside the sprites.
            GrowableBuffer mPresences;

            /// How many of each the copy holds, for the bin that copies them.
            std::uint32_t mSpriteCount = 0;
            std::uint32_t mEmitterCount = 0;
            std::uint32_t mPresenceCount = 0;

            /// How many of the sprites are lit as a puff is, the additive ones' glow left out: `SpriteSource`.
            std::uint32_t mLitSpriteCount = 0;

            /// What one copy of them occupies. Beside the declarations, because a table added above
            /// and forgotten here is a figure that quietly stops accounting for it, which two of
            /// them were.
            VkDeviceSize getBytes() const;
        };

        /// Reserves room for the scene's attributes, copies in the runs `meshes` names — a deforming
        /// mesh's normals into the posed blocks — and stages their rows of the mesh table. Per mesh
        /// and not per scene, because that is what an arrival is. Nothing is ordered here.
        void writeMeshes(Batch& batch, const SceneDesc& scene, std::span<const MeshIndex> meshes);

        /// Which runs `writeMaterialRuns` stages: every one, for a table a scene is made with, or what
        /// arrived since the last clear.
        enum class Runs : std::uint8_t
        {
            Whole,
            Arrived,
        };

        /// Stages the layer and mask runs `runs` names, a table grown past its room first by a copy of
        /// what it holds. What it stages is not ordered here.
        void writeMaterialRuns(Batch& batch, const SceneDesc& scene, Runs runs);

        /// Writes the material rows `slot`'s copy owes.
        void shade(const SceneDesc& scene, FrameSlot slot, Uploads& uploads);

        /// The row of the units' transforms `written`, the material at `material`, is read through, taken, rewritten or
        /// given back as it now reads one or not (`Material::readsUnitTransforms`): nothing where it reads none.
        std::optional<UnitTransformIndex> transformsOf(MaterialRecordIndex material, const Material& written);

        // What the scene is made of, written on arrival and read by every frame: one copy, because
        // an arrival writes it on the queue, behind every frame in flight.
        BlockedBuffer mTexCoords{ Shaders::VERTEX_BLOCK, sizeof(osg::Vec2f) };

        /// The sets past the first, in runs of their own: `Rtx::MeshRange::mExtraTexCoords`.
        BlockedBuffer mExtraTexCoords{ Shaders::VERTEX_BLOCK, sizeof(osg::Vec2f) };
        BlockedBuffer mColours{ Shaders::VERTEX_BLOCK, sizeof(Shaders::GpuVertexColour) };

        /// The static meshes' positions, which the bottom levels were built over and a committed
        /// triangle's corners are read from (`GpuTables::mPositionBlocks`); a deforming mesh's run
        /// is left unwritten, its pose being the acceleration's.
        BlockedBuffer mPositions{ Shaders::VERTEX_BLOCK, sizeof(osg::Vec3f) };

        /// A material's layers and the weights a layer places, one copy each for the same reason.
        /// Plain buffers made at the scene's room and grown by doubling past it, keeping what they
        /// hold, because a shader reaches a run by its offset from one address; the masks are
        /// megabytes, which is what a copy per frame in flight cost.
        GrowableBuffer mLayers;
        GrowableBuffer mMasks;

        /// One row a mesh slot, so a hit can turn its slot into offsets into the tables above. **One
        /// copy, written on the queue**, as the layers are: a row changes only where a mesh arrives,
        /// and a slot handed out again has its row staged behind the frame in flight that still
        /// traces the mesh that was there. `mMeshRows` is what it is staged from, whole where it grew.
        GrowableBuffer mMeshTable;
        RowVector<Shaders::GpuMesh, MeshIndex> mMeshRows;

        // Host-written and rewritten from `place`, not uploaded once.
        PerSlot<Tables> mTables;

        std::vector<Shaders::GpuPresence> mPresenceScratch;

        /// Cleared and refilled by `place`, never freed: the light cells a copy owes in order, and
        /// the runs of the cells' table and of the list they write.
        std::vector<std::uint32_t> mCellOrder;
        std::vector<CopyRun> mCellRuns;
        std::vector<CopyRun> mListRuns;

        /// What the material table's runs stood at when they were last staged, which `shade` checks
        /// against: a run that arrived without an `extend` to stage it would be shaded stale for its
        /// life, and only a terrain chunk makes one — with its mesh, which is what brings the
        /// `extend`.
        std::uint64_t mStagedRuns = 0;

        /// What a hit turns its slot into: the mesh, the material, the opacity and the motion. Its
        /// own table rather than a field of `Tables`, because the copies and what each of them
        /// still owes are one thing and belong to one object (`SlotTable`).
        SlotTable<Shaders::GpuInstance, PlacementIndex> mInstanceTable;

        /// The untextured material a placement with none wears, and every material the scene holds
        /// a row after it — `Shaders::MATERIAL_ROW_FIRST`.
        SlotTable<Shaders::GpuMaterial, MaterialRecordIndex> mMaterialTable;

        /// Beside each material's row, at its index, the maps a mod's surfaces bind past the diffuse
        /// (`Shaders::GpuMaterialMaps`).
        SlotTable<Shaders::GpuMaterialMaps, MaterialRecordIndex> mMaterialMapTable;

        /// The units' transforms of the materials that read their own (`Shaders::GpuUnitTransforms`), a row each named
        /// from its maps' row, the first row nobody's; which row each material's is, where it has one; and the rows
        /// given back, which the next material to need one takes first (`transformsOf`). As many rows at the most as
        /// the material table has.
        SlotTable<Shaders::GpuUnitTransforms, UnitTransformIndex> mUnitTransformTable;
        RowVector<UnitTransformIndex, MaterialRecordIndex> mTransformsOf;
        SlotPool<UnitTransformIndex> mFreeTransforms;

        /// A standing mesh's normals in the shared blocks, by its vertex offset, and a deforming
        /// mesh's in the posed blocks, by its bind offset as its pose is (`MeshRange::mBindOffset`):
        /// `SkinPass` poses them as it poses the body, and an arrival writes its bind normals first,
        /// so a body the pass has not reached holds what a hit can read. One posed copy and not one
        /// a frame in flight: no frame reads another's normals as it reads the poses for motion,
        /// and the pass writes them on the queue behind every frame that read the last.
        JoinedBlocks mNormals{ Shaders::VERTEX_BLOCK, sizeof(std::uint32_t), Shaders::POSED_FIRST_BLOCK };

        /// `Rtx::packTangent`'s words, kept as the normals are.
        JoinedBlocks mTangents{ Shaders::VERTEX_BLOCK, sizeof(std::uint32_t), Shaders::POSED_FIRST_BLOCK };

        /// Kept because the pass writes its geometry into the frame's block, which no table carries.
        LightGrid mLightGrid;
    };
}
