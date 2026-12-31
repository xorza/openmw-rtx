#include "scenebuffers.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <glm/vec4.hpp>

#include <components/common/containers/rowindex.hpp>
#include <components/common/containers/rowspan.hpp>
#include <components/common/containers/runs.hpp>
#include <components/rtx/base/index.hpp>
#include <components/rtx/scene/instancerecord.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sprite.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/bufferusage.hpp>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/uploads.hpp>

namespace RtxVulkan {
namespace {
/// What a material's vertex-colour mode is worth to the shader: one bit, or none. The
/// shader does a `mix` against a weight, and the host settles which colour the weight picks.
std::uint32_t vertexColourFlag(const Rtx::VertexColour colour) {
    switch (colour) {
        case Rtx::VertexColour::Tint:
            return Rtx::Shaders::MATERIAL_VERTEX_TINT | Rtx::Shaders::MATERIAL_VERTEX_AMBIENT;
        case Rtx::VertexColour::Diffuse:
            return Rtx::Shaders::MATERIAL_VERTEX_TINT;
        case Rtx::VertexColour::Ambient:
            return Rtx::Shaders::MATERIAL_VERTEX_AMBIENT;
        case Rtx::VertexColour::Glow:
            return Rtx::Shaders::MATERIAL_VERTEX_GLOW;
        case Rtx::VertexColour::None:
            break;
    }

    return 0u;
}

// The optional maps cross as the scene's own index, so the scene's "none" has to be the one
// the shaders test for.
static_assert(
    Rtx::TextureIndex(sNoRow).at() == Rtx::Shaders::NO_TEXTURE,
    "a material's missing map crosses as a texture"
);

Rtx::Shaders::GpuMaterial toGpu(const Rtx::Material& material) {
    // Every side passes where the material is no cutout, so the shader's comparison agrees
    // with `Material::isCutout`, which decided whether traversal would ever make it. A
    // material with no diffuse names the neutral slot (`TEXTURE_NEUTRAL`) so the shader reads
    // one path, and ground that kept its stack says so with a bit.
    const bool untextured = material.mDiffuse == sNoRow;
    const Rtx::AlphaTest test
        = material.isCutout() ? material.getAlphaTest() : Rtx::AlphaTest{ .mPasses = Rtx::Shaders::ALPHA_PASSES_ALL };
    const Rtx::Material::Traversed traversed = material.getTraversed();
    // A soft edge's row carries its floor where the reference stands, its cut being the one every soft
    // edge has (`GpuMaterial::mAlphaReference`).
    if (material.isSoftEdged()) {
        assert(test.mReference == Rtx::Shaders::ALPHA_BLEND_CUTOFF);
    }

    const std::uint16_t apart = material.getUnitsApart();
    const auto apartAt
        = [&](const std::uint8_t unit, const std::uint32_t flag) { return ((apart >> unit) & 1u) != 0u ? flag : 0u; };
    return Rtx::Shaders::GpuMaterial{
        .mDiffuse = untextured ? Rtx::Shaders::TEXTURE_NEUTRAL : material.mDiffuse.at(),
        .mAlphaReference = material.isSoftEdged() ? material.getSoftEdgeFloor() : test.mReference,

        // One where the surface is all there, so traversal branches on a number rather than
        // on a mode it was never sent. A blend and not a translucency: `isTranslucent` asks
        // whether what stands behind shows through, which an additive sheet answers no to while
        // still weighing what it adds by the same alpha. Asked that way, a sheet an
        // `NifOsg::AlphaController` holds at nought would stand at full strength (the rays
        // around the Heart of Lorkhan would shine before the heart is struck).
        .mOpacity = material.isBlended() ? material.mOpacity : 1.0f,
        .mFlags = (material.isMedium() ? Rtx::Shaders::MATERIAL_MEDIUM : 0u)
            | (material.isTranslucent() ? Rtx::Shaders::MATERIAL_TRANSLUCENT : 0u)
            | (material.isSoftEdged() ? Rtx::Shaders::MATERIAL_SOFT_EDGE : 0u)
            | (untextured && material.mLayers.mCount > 0 ? Rtx::Shaders::MATERIAL_STACKED : 0u)
            | (!untextured && material.mLayers.mCount > 0 && material.mFlatten != Rtx::GroundFlattening::Every
                    ? Rtx::Shaders::MATERIAL_STACKED_SEEN
                    : 0u)
            | (material.mRelief.has_value() ? Rtx::Shaders::MATERIAL_PARALLAX : 0u)
            | vertexColourFlag(material.mVertexColour) | (material.mLampLit ? 0u : Rtx::Shaders::MATERIAL_NO_LAMPS)
            | (material.readsMapsRow() ? Rtx::Shaders::MATERIAL_MOD_MAPS : 0u)
            | (traversed.mMapped ? Rtx::Shaders::MATERIAL_MAPPED : 0u)
            | (traversed.mRelief ? Rtx::Shaders::MATERIAL_RELIEF : 0u)
            | (material.mGroundcover ? Rtx::Shaders::MATERIAL_GROUNDCOVER : 0u)
            | apartAt(material.mDarkUnit, Rtx::Shaders::MATERIAL_DARK_APART)
            | apartAt(material.mEmissiveUnit, Rtx::Shaders::MATERIAL_EMISSIVE_APART)
            | (material.isAdditive() && material.mBlend == Rtx::BlendKind::AddWhole ? Rtx::Shaders::MATERIAL_ADD_WHOLE
                                                                                    : 0u)
            | ((material.mDarkUnit & Rtx::Shaders::MATERIAL_UNIT_MASK) << Rtx::Shaders::MATERIAL_DARK_UNIT_SHIFT)
            | ((material.mEmissiveUnit & Rtx::Shaders::MATERIAL_UNIT_MASK)
                << Rtx::Shaders::MATERIAL_EMISSIVE_UNIT_SHIFT)
            | (test.mPasses << Rtx::Shaders::MATERIAL_ALPHA_PASSES_SHIFT),
        .mTextureTransform = material.getTextureTransform(),
        .mLayerOffset = material.mLayers.mOffset,
        .mLayerCount = material.mLayers.mCount,
        .mEmissive = material.mEmissive.at(),
        .mDiffuseColour = material.mDiffuseColour,
        .mAmbientColour = material.getAmbientColour(),
        .mEmissiveColour = material.mEmissiveColour,
        .mEnvironment = material.mEnvironment.at(),
        .mEnvironmentColour = material.mEnvironmentColour,
        .mDark = material.mDark.at(),
        .mNormal = material.mNormal.at(),
        .mSpecular = material.mSpecular.at(),
        .mRelief = material.mRelief.has_value()
            ? std::uint32_t{ material.mRelief->mLow } | std::uint32_t{ material.mRelief->mHigh } << 8u
            : 0u,
    };
}

/// The row beside a material's that holds the maps a mod's surfaces bind past the diffuse
/// (`Shaders::GpuMaterialMaps`), naming `transforms`, the row of its units' transforms, where it has one.
Rtx::Shaders::GpuMaterialMaps toGpuMaps(
    const Rtx::Material& material,
    const std::optional<UnitTransformIndex> transforms
) {
    return Rtx::Shaders::GpuMaterialMaps{
        .mBumpMatrix = material.mBumpMatrix,
        .mBumpLuma = material.mBumpLuma,
        .mDetail = material.mDetail.at(),
        .mDecal = material.mDecal.at(),
        .mBump = material.mBump.at(),
        .mGloss = material.mGloss.at(),
        .mUnits = ((material.mDetailUnit & Rtx::Shaders::MATERIAL_UNIT_MASK) << Rtx::Shaders::MAP_UNIT_DETAIL_SHIFT)
            | ((material.mDecalUnit & Rtx::Shaders::MATERIAL_UNIT_MASK) << Rtx::Shaders::MAP_UNIT_DECAL_SHIFT)
            | ((material.mBumpUnit & Rtx::Shaders::MATERIAL_UNIT_MASK) << Rtx::Shaders::MAP_UNIT_BUMP_SHIFT)
            | ((material.mGlossUnit & Rtx::Shaders::MATERIAL_UNIT_MASK) << Rtx::Shaders::MAP_UNIT_GLOSS_SHIFT)
            | (std::uint32_t{ material.getUnitsApart() } << Rtx::Shaders::MAP_UNITS_APART_SHIFT),
        .mTransforms = transforms.has_value() ? transforms->at() : Rtx::Shaders::UNIT_TRANSFORMS_NONE,
    };
}

/// The row of `material`'s units' transforms (`Shaders::GpuUnitTransforms`).
Rtx::Shaders::GpuUnitTransforms toGpuTransforms(const Rtx::Material& material) {
    Rtx::Shaders::GpuUnitTransforms row{};
    std::ranges::copy(material.mUnitTransforms, std::begin(row.mUnits));
    return row;
}

/// A drawable with no state set has no material, and `sNoRow` is not somewhere the shader
/// can be allowed to look. One untextured row costs less than a branch per hit, and every
/// instance that had nothing points at it — `Shaders::MATERIAL_ROW_UNTEXTURED`.
Rtx::Shaders::GpuMaterial sentinelMaterial() {
    return Rtx::Shaders::GpuMaterial{
        .mDiffuse = Rtx::Shaders::TEXTURE_NEUTRAL,
        .mAlphaReference = 0.0f,
        .mOpacity = 1.0f,
        .mFlags = Rtx::Shaders::ALPHA_PASSES_ALL << Rtx::Shaders::MATERIAL_ALPHA_PASSES_SHIFT,
        .mTextureTransform = glm::vec4(1.0f, 1.0f, 0.0f, 0.0f),
        .mLayerOffset = 0,
        .mLayerCount = 0,
        .mEmissive = Rtx::Shaders::NO_TEXTURE,
        .mDiffuseColour = glm::vec3(1.0f, 1.0f, 1.0f),
        .mAmbientColour = glm::vec3(1.0f, 1.0f, 1.0f),
        .mEmissiveColour = glm::vec3(0.0f, 0.0f, 0.0f),
        .mEnvironment = Rtx::Shaders::NO_TEXTURE,
        .mEnvironmentColour = glm::vec3(1.0f, 1.0f, 1.0f),
        .mDark = Rtx::Shaders::NO_TEXTURE,
        .mNormal = Rtx::Shaders::NO_TEXTURE,
        .mSpecular = Rtx::Shaders::NO_TEXTURE,
    };
}
} // namespace

SceneBuffers::SceneBuffers(
    const Device& device,
    Batch& batch,
    const Rtx::SceneDesc& scene,
    std::span<const Rtx::MeshIndex> everyMesh,
    RowSpan<const Rtx::InstanceRecord, Rtx::PlacementIndex> records,
    const std::uint32_t slots,
    const Rtx::SceneRoom& room
)
    : mTexCoords(device.getMakers(), Rtx::Shaders::VERTEX_BLOCK, sizeof(glm::vec2), sTableUsage, "uvs")
    , mExtraTexCoords(device.getMakers(), Rtx::Shaders::VERTEX_BLOCK, sizeof(glm::vec2), sTableUsage, "extra uvs")
    , mColours(
          device.getMakers(),
          Rtx::Shaders::VERTEX_BLOCK,
          sizeof(Rtx::Shaders::GpuVertexColour),
          sTableUsage,
          "vertex colours"
      )
    , mPositions(device.getMakers(), Rtx::Shaders::VERTEX_BLOCK, sizeof(glm::vec3), sBuildInputUsage, "positions")
    , mLayers(device.getMakers(), BufferKind::DeviceLocal, sTableKeptUsage, "layers")
    , mMasks(device.getMakers(), BufferKind::DeviceLocal, sTableKeptUsage, "masks")
    , mMeshTable(device.getMakers(), BufferKind::DeviceLocal, sTableFilledUsage, "meshes")
    , mTables(slots, [&](FrameSlot) { return Tables(device); })
    , mInstanceTable(device.getMakers(), slots, sTableUsage, "instance rows")
    , mMaterialTable(device.getMakers(), slots, sTableUsage, "materials")
    , mMaterialMapTable(device.getMakers(), slots, sTableUsage, "material maps")
    , mUnitTransformTable(device.getMakers(), slots, sTableUsage, "unit transforms")
    , mNormals(
          device.getMakers(),
          1,
          Rtx::Shaders::VERTEX_BLOCK,
          sizeof(std::uint32_t),
          Rtx::Shaders::POSED_FIRST_BLOCK,
          sTableUsage,
          "normals"
      )
    , mTangents(
          device.getMakers(),
          1,
          Rtx::Shaders::VERTEX_BLOCK,
          sizeof(std::uint32_t),
          Rtx::Shaders::POSED_FIRST_BLOCK,
          sTableUsage,
          "tangents"
      ) {
    mInstanceTable.reserve(room.mPlacements);
    mMeshTable.ensure(VkDeviceSize{ room.mMeshes } * sizeof(Rtx::Shaders::GpuMesh));
    mMeshRows.reserve(room.mMeshes);
    mMaterialTable.reserve(room.mMaterials);
    mMaterialMapTable.reserve(room.mMaterials);

    // **Every unit untransformed first** (`Shaders::UNIT_TRANSFORMS_NONE`), which every material whose maps read no
    // transform names, and which no material takes.
    mUnitTransformTable.grow(1);
    Rtx::Shaders::GpuUnitTransforms& none
        = mUnitTransformTable.write(UnitTransformIndex(Rtx::Shaders::UNIT_TRANSFORMS_NONE));
    std::ranges::fill(none.mUnits, glm::vec4(1.0f, 1.0f, 0.0f, 0.0f));

    // At the room or what the scene reaches, so the first stage copies nothing.
    mLayers.ensure(
        std::max<VkDeviceSize>(room.mLayers, scene.materials().getLayers().size()) * sizeof(Rtx::Shaders::GpuLayer)
    );
    mMasks.ensure(std::max<VkDeviceSize>(room.mMasks, scene.materials().getMaskRuns().getEnd()) * sizeof(float));
    {
        Uploads arrived(batch);
        writeMeshes(arrived, scene, everyMesh);
        writeMaterialRuns(arrived, scene, Runs::Whole);
        arrived.order();
    }

    // The posed copy holds every body's bind normals from here.
    mNormals.getOwn().settle(FrameSlot{});
    mTangents.getOwn().settle(FrameSlot{});

    // The frame tables come from `place`, which is also where they are written when a material
    // changes. Every copy is empty here, so the first write of each makes its buffer and fills
    // it whole, through this batch and ahead of what it records next.
    Uploads uploads(batch);
    place(scene, records, {}, FrameSlot{}, uploads);
    uploads.order();
}

void SceneBuffers::extend(Batch& batch, const Rtx::SceneDesc& scene) {
    Uploads uploads(batch);
    writeMeshes(uploads, scene, scene.meshes().getArrived());
    writeMaterialRuns(uploads, scene, Runs::Arrived);

    // What is built out of the blocks was copied a moment ago, and the acceleration structures
    // built from them are recorded into this same command buffer. One dependency for every
    // block and every run, because they are read together.
    uploads.order();
}

void SceneBuffers::writeMeshes(Uploads& uploads, const Rtx::SceneDesc& scene, std::span<const Rtx::MeshIndex> meshes) {
    Batch& batch = uploads.getBatch();

    // Whole runs here and a mesh at a time afterwards. Only a skinned body's normals change,
    // so filling these when the mesh arrives is a load's cost and every frame after it pays for
    // what actually moved.
    const std::uint32_t vertices = scene.meshes().getVertexRuns().getEnd();
    mTexCoords.reserve(batch, vertices);
    mExtraTexCoords.reserve(batch, scene.meshes().getExtraRuns().getEnd());
    mColours.reserve(batch, vertices);
    mPositions.reserve(batch, vertices);
    const std::uint32_t posed = scene.deformers().getBindVertexCount();
    mNormals.reserve(batch, vertices, posed);
    mTangents.reserve(batch, vertices, posed);

    // **Out of the arrivals**, the host's one copy of a mesh, which goes once this hand-over has it.
    for (const Rtx::MeshIndex mesh : meshes) {
        const Rtx::MeshRange& range = scene.meshes().getRows()[mesh];
        if (range.mVertices.empty()) {
            continue;
        }

        const Rtx::MeshGeometry geometry = scene.meshes().getArrival(mesh);
        if (range.mDeformed.has_value()) {
            mNormals.getOwn().at(FrameSlot{}).writeAt(uploads, range.mDeformed->mBindOffset, geometry.mNormals);
            mTangents.getOwn().at(FrameSlot{}).writeAt(uploads, range.mDeformed->mBindOffset, geometry.mTangents);
        } else {
            mNormals.getShared().writeAt(uploads, range.mVertices.mOffset, geometry.mNormals);
            mTangents.getShared().writeAt(uploads, range.mVertices.mOffset, geometry.mTangents);
            mPositions.writeAt(uploads, range.mVertices.mOffset, geometry.mPositions);
        }

        mTexCoords.writeAt(uploads, range.mVertices.mOffset, geometry.mTexCoords);
        mColours.writeAt(uploads, range.mVertices.mOffset, geometry.mColours);

        if (!range.mExtraTexCoords.empty()) {
            mExtraTexCoords.writeAt(uploads, range.mExtraTexCoords.mOffset, geometry.mExtraTexCoords);
        }
    }

    mMeshRows.resize(scene.meshes().getRows().size());
    for (const Rtx::MeshIndex at : meshes) {
        const Rtx::MeshRange& mesh = scene.meshes().getRows()[at];
        mMeshRows[at] = Rtx::Shaders::GpuMesh{
            .mVertexOffset = mesh.mVertices.mOffset,
            .mIndexOffset = mesh.mIndices.mOffset,
            .mShape = (mesh.mShape.mSheet ? Rtx::Shaders::MESH_SHEET : 0u)
                | (mesh.mTangents ? Rtx::Shaders::MESH_TANGENTS : 0u),
            .mExtraTexCoordOffset = mesh.mExtraTexCoords.empty() ? Rtx::Shaders::NO_RUN : mesh.mExtraTexCoords.mOffset,
            .mVertexCount = mesh.mVertices.mCount,
            .mUnitSets = mesh.mUnitSets,
            .mBindOffset = mesh.mDeformed.has_value() ? mesh.mDeformed->mBindOffset : Rtx::Shaders::NO_RUN,
            .mNormalShift = mesh.mDeformed.has_value() ? Rtx::Shaders::POSED_FIRST_BLOCK * Rtx::Shaders::VERTEX_BLOCK
                    + mesh.mDeformed->mBindOffset - mesh.mVertices.mOffset
                                                       : 0u,
        };
    }

    // Whole where the table was made again, and the rows that arrived otherwise, a run of
    // neighbouring slots one copy: a scene's slots arrive in order where none was freed.
    if (mMeshTable.ensure(std::max<std::size_t>(mMeshRows.size(), 1) * sizeof(Rtx::Shaders::GpuMesh))) {
        uploads.write(mMeshTable.get(), 0, std::as_bytes(mMeshRows.items()));
        return;
    }

    const std::span<const Rtx::Shaders::GpuMesh> rows = mMeshRows.items();
    for (std::size_t first = 0; first < meshes.size();) {
        std::size_t last = first;
        while (last + 1 < meshes.size() && meshes[last + 1].at() == meshes[last].at() + 1) {
            ++last;
        }
        uploads.write(
            mMeshTable.get(), VkDeviceSize{ meshes[first].at() } * sizeof(Rtx::Shaders::GpuMesh),
            std::as_bytes(rows.subspan(meshes[first].at(), last - first + 1))
        );
        first = last + 1;
    }
}

SpriteSource SceneBuffers::describeSprites(const FrameSlot slot) const {
    // The bin copies the one and reads the other in the submit it records into, which is
    // the next one: the address says so of the emitters, and the copy of the sprites.
    const Tables& tables = mTables.at(slot);

    return SpriteSource{
        .mSprites = &tables.mSprites.get(),
        .mEmitters = tables.mEmitters.get().addressFor(),
        .mSpriteCount = tables.mSpriteCount,
        .mEmitterCount = tables.mEmitterCount,
        .mPresences = tables.mPresences.get().addressFor(),
        .mPresenceCount = tables.mPresenceCount,
        .mLitSpriteCount = tables.mLitSpriteCount,
    };
}

std::optional<UnitTransformIndex> SceneBuffers::transformsOf(
    const Rtx::MaterialRecordIndex material,
    const Rtx::Material& written
) {
    mTransformsOf.growTo(material, UnitTransformIndex());
    UnitTransformIndex& held = mTransformsOf[material];
    if (!written.readsUnitTransforms()) {
        if (!held.isNone()) {
            mFreeTransforms.free(held);
        }
        held = UnitTransformIndex();
        return std::nullopt;
    }

    // The lowest free row, or one past the last: a row is the material's for as long as it reads one, and goes
    // back when it stops or its slot holds another material that does not.
    if (held.isNone()) {
        held = mFreeTransforms.take();
        if (held.isNone()) {
            held = UnitTransformIndex(static_cast<std::uint32_t>(mUnitTransformTable.size()));
            mUnitTransformTable.grow(mUnitTransformTable.size() + 1);
        }
    }
    mUnitTransformTable.writeChanged(held, toGpuTransforms(written));
    return held;
}

void SceneBuffers::shade(const Rtx::SceneDesc& scene, const FrameSlot slot, Uploads& uploads) {
    const auto materials = scene.materials().getRows();

    // Every row once, where the table is made, and the rows the scene wrote after: a material
    // added, or one a flipbook rewrote. The untextured row stands first (`MATERIAL_ROW_FIRST`),
    // so a table that grows only appends.
    const bool made = mMaterialTable.size() == 0;
    mMaterialTable.grow(materials.size() + Rtx::Shaders::MATERIAL_ROW_FIRST);
    mMaterialMapTable.grow(materials.size() + Rtx::Shaders::MATERIAL_ROW_FIRST);

    // Every row of a material at once, so the tables never disagree about one.
    const auto write = [&](const Rtx::MaterialRecordIndex row, const Rtx::Material& material) {
        mMaterialTable.write(row) = toGpu(material);
        mMaterialMapTable.write(row) = toGpuMaps(material, transformsOf(row, material));
    };
    if (made) {
        mMaterialTable.write(Rtx::MaterialRecordIndex(Rtx::Shaders::MATERIAL_ROW_UNTEXTURED)) = sentinelMaterial();
        mMaterialMapTable.write(Rtx::MaterialRecordIndex(Rtx::Shaders::MATERIAL_ROW_UNTEXTURED))
            = toGpuMaps(Rtx::Material{}, std::nullopt);
        for (const Rtx::MaterialIndex at : Common::everyRow<Rtx::MaterialIndex>(materials.size())) {
            write(Rtx::materialRecordOf(at), materials[at]);
        }
    } else {
        for (const Rtx::MaterialIndex at : scene.materials().getWritten()) {
            write(Rtx::materialRecordOf(at), materials[at]);
        }
    }

    mMaterialTable.sync(slot, uploads);
    mMaterialMapTable.sync(slot, uploads);
    mUnitTransformTable.sync(slot, uploads);

    assert(
        mStagedRuns == scene.materials().getRunRevision()
        && "layer or mask runs arrived without an extend to stage them"
    );
}

void SceneBuffers::writeMaterialRuns(Uploads& uploads, const Rtx::SceneDesc& scene, const Runs runs) {
    const std::span<const Rtx::MaterialLayer> layers = scene.materials().getLayers();
    const Rtx::ArrivedRuns& arrived = scene.materials().getArrivedRuns();

    // On the queue, run by run: a run an arrival was given may still be read by a frame in
    // flight, and the copy recorded here runs behind that frame. A growth keeps what the table
    // holds, copied on the queue, so what is staged is what arrived and not megabytes of masks
    // on a crossing frame. A table a scene is made with stages its layers whole, since the
    // arrivals since the last clear are not every layer run a world holds; its masks are its
    // arrivals however it is made, the host's one copy of them, and a scene's first hand-over
    // has every mask among them.
    Batch& batch = uploads.getBatch();
    mLayers.ensureKeeping(batch, layers.size() * sizeof(Rtx::Shaders::GpuLayer));
    mMasks.ensureKeeping(batch, VkDeviceSize{ scene.materials().getMaskRuns().getEnd() } * sizeof(float));

    if (runs == Runs::Whole) {
        uploads.write(mLayers.get(), 0, std::as_bytes(layers));
    } else {
        for (const Run run : arrived.mLayers) {
            uploads.write(mLayers.get(), run.mOffset * sizeof(Rtx::Shaders::GpuLayer), std::as_bytes(run.in(layers)));
        }
    }
    for (const Rtx::ArrivedMask& mask : arrived.mMasks) {
        uploads.write(mMasks.get(), mask.mRun.mOffset * sizeof(float), std::as_bytes(arrived.weightsOf(mask)));
    }

    mStagedRuns = scene.materials().getRunRevision();
}

void SceneBuffers::place(
    const Rtx::SceneDesc& scene,
    RowSpan<const Rtx::InstanceRecord, Rtx::PlacementIndex> records,
    std::span<const Rtx::PlacementIndex> changed,
    const FrameSlot slot,
    Uploads& uploads
) {
    shade(scene, slot, uploads);

    Tables& tables = mTables.at(slot);

    // Indexed by slot, gaps included. A hit reads its slot back as the custom index and
    // looks the row up here directly, so a table that closed its gaps would answer for the
    // wrong placement. A gap's row is never read, so it is never written either.
    const std::size_t had = mInstanceTable.size();
    mInstanceTable.grow(records.size());

    const auto placeRow = [&](const Rtx::PlacementIndex at) {
        const Rtx::InstanceRecord& record = records[at];
        if (!record.mPlaced) {
            return;
        }

        Rtx::Shaders::GpuInstance& row = mInstanceTable.write(at);
        row.mMesh = record.mMesh.at();
        row.mMaterial = record.mMaterial == sNoRow ? Rtx::Shaders::MATERIAL_ROW_UNTEXTURED
                                                   : Rtx::materialRecordOf(record.mMaterial).at();
        row.mOpacity = record.mOpacity;
        row.mClass = record.mClass | (record.mLampBody ? Rtx::Shaders::INSTANCE_LAMP_BODY : 0u)
            | (record.mKey & Rtx::Shaders::INSTANCE_KEY_BITS);
        row.mTile = record.mAbout.getTile();

        const auto rowOf = [](const Rtx::Transform3x4& transform, const std::size_t r) {
            return glm::vec4(
                transform.mRows[r][0], transform.mRows[r][1], transform.mRows[r][2], transform.mRows[r][3]
            );
        };
        for (std::size_t r = 0; r < 3; ++r) {
            row.mMotion[r] = rowOf(record.mMotion, r);
            row.mToWorld[r] = rowOf(record.mTransform, r);
            row.mToObject[r] = rowOf(record.mInverse, r);
        }
    };

    // The rows this placement wrote, and whatever the table grew by. A world is tens of
    // thousands of placements and a frame moves hundreds; writing every row to change those was
    // a memcpy of megabytes a frame. Which copies are then behind is the table's own answer,
    // and it is the same answer the acceleration structure's rows get from the same list.
    for (const Rtx::PlacementIndex at : Common::rowsBetween<Rtx::PlacementIndex>(had, records.size())) {
        placeRow(at);
    }

    for (const Rtx::PlacementIndex at : changed) {
        placeRow(at);
    }

    mInstanceTable.sync(slot, uploads);

    mLightGrid.rebuild(scene.lights());
    for (Tables& copy : mTables.live()) {
        if (mLightGrid.wasMadeAgain()) {
            copy.mLightCellsOwed.oweEverything();
        } else {
            copy.mLightCellsOwed.owe(mLightGrid.getRewritten());
        }
    }

    // The tables go over as they lie: the scene's rows are the device's, so a placement is a
    // copy and never a conversion. Empty ones included: something has to stand at every
    // address the frame carries, and what stops the shader reading an empty table is its count.
    // Grown past each high by twice, because a crowd walking in raises the high a few rows a frame.
    const std::span<const Rtx::Light> lights = scene.lights();
    const std::span<const Rtx::Shaders::GpuLightCell> lightCells = mLightGrid.getCells();
    const std::span<const std::uint32_t> lightList = mLightGrid.getList();
    const std::span<const Rtx::SpriteEmitter> emitters = scene.emitters();
    const std::span<const Rtx::Sprite> sprites = scene.sprites();
    scene.placements().describePresences(scene.meshes().getRows(), scene.getOrigin(), mPresenceScratch);
    const std::span<const Rtx::Shaders::GpuPresence> presences = mPresenceScratch;

    tables.mLights.ensure(lights.size_bytes());
    if (tables.mLightCells.ensure(lightCells.size_bytes())) {
        tables.mLightCellsOwed.oweEverything();
    }
    if (tables.mLightList.ensure(lightList.size_bytes())) {
        tables.mLightCellsOwed.oweEverything();
    }
    tables.mEmitters.ensure(emitters.size_bytes());
    tables.mSprites.ensure(sprites.size_bytes());
    tables.mPresences.ensure(presences.size_bytes());

    uploads.write(tables.mLights.get(), 0, lights);
    if (tables.mLightCellsOwed.owesEverything()) {
        uploads.write(tables.mLightCells.get(), 0, lightCells);
        uploads.write(tables.mLightList.get(), 0, lightList);
    } else {
        // Each cell owed and its two runs of the list, in order, as one write a table.
        mCellOrder.clear();
        for (const Rtx::LightCellIndex cell : tables.mLightCellsOwed.getRows()) {
            mCellOrder.push_back(cell.at());
        }
        std::ranges::sort(mCellOrder);
        mCellRuns.clear();
        mListRuns.clear();
        appendRowRuns(mCellOrder, sizeof(Rtx::Shaders::GpuLightCell), mCellRuns);
        for (const std::uint32_t cell : mCellOrder) {
            const Rtx::Shaders::GpuLightCell& held = lightCells[cell];
            for (std::uint32_t key = 0; key < 2; ++key) {
                const VkDeviceSize at
                    = VkDeviceSize{ held.mFirst[static_cast<std::int32_t>(key)] } * sizeof(std::uint32_t);
                appendRun(
                    mListRuns,
                    CopyRun{ .mFrom = at,
                        .mTo = at,
                        .mSize = VkDeviceSize{ held.mCount[static_cast<std::int32_t>(key)] } * sizeof(std::uint32_t) }
                );
            }
        }
        uploads.writeRuns(tables.mLightCells.get(), std::as_bytes(lightCells), mCellRuns);
        uploads.writeRuns(tables.mLightList.get(), std::as_bytes(lightList), mListRuns);
    }
    tables.mLightCellsOwed.settle();
    uploads.write(tables.mEmitters.get(), 0, emitters);

    // Unshaded, which is what a trace's bin copies and shades for its own sun.
    uploads.write(tables.mSprites.get(), 0, sprites);
    tables.mSpriteCount = static_cast<std::uint32_t>(sprites.size());
    tables.mEmitterCount = static_cast<std::uint32_t>(emitters.size());
    tables.mLitSpriteCount = 0;
    for (const Rtx::SpriteEmitter& emitter : emitters) {
        tables.mLitSpriteCount += (emitter.mFlags & Rtx::Shaders::EMITTER_ADDITIVE) == 0u ? emitter.mCount : 0u;
    }
    uploads.write(tables.mPresences.get(), 0, presences);
    tables.mPresenceCount = static_cast<std::uint32_t>(presences.size());

    // The normals of anything skinned are not written here: a cell's are the same from one
    // frame to the next, and a body's are what `SkinPass` computed into this copy ahead of this.
}

void SceneBuffers::finishReads(CommandPool& pool, const FrameSlot slot) const {
    mInstanceTable.finishReads(pool, slot);
    mMaterialTable.finishReads(pool, slot);
    mMaterialMapTable.finishReads(pool, slot);
    mUnitTransformTable.finishReads(pool, slot);

    const Tables& tables = mTables.at(slot);
    pool.awaitRead(tables.mLights.get().getReadStamp(), "a trace still reading a copy's lights");
    pool.awaitRead(tables.mLightCells.get().getReadStamp(), "a trace still reading a copy's light cells");
    pool.awaitRead(tables.mLightList.get().getReadStamp(), "a trace still reading a copy's light list");
    pool.awaitRead(tables.mEmitters.get().getReadStamp(), "a trace still reading a copy's emitters");
    pool.awaitRead(tables.mSprites.get().getReadStamp(), "a trace's bin still copying a copy's sprites");
    pool.awaitRead(tables.mPresences.get().getReadStamp(), "a trace's bin still reading a copy's presences");
}

void SceneBuffers::describeTables(const FrameSlot slot, Rtx::Shaders::GpuTables& into) const {
    const Tables& tables = mTables.at(slot);

    // What the block hands out, the submit it is recorded into reads — which is the next one,
    // whether it is a frame's trace or a picture's deferred batch — and `addressFor` is what
    // says so of each. Every host write of any of these then checks the stamp, so a table
    // rewritten under a trace is an assert and not a fault.
    into.mNormalBlocks = mNormals.getTableAddress(FrameSlot{});
    into.mTangentBlocks = mTangents.getTableAddress(FrameSlot{});
    into.mTexCoordBlocks = mTexCoords.getTableAddress();
    into.mColourBlocks = mColours.getTableAddress();
    into.mPositionBlocks = mPositions.getTableAddress();
    into.mExtraTexCoordBlocks = mExtraTexCoords.getTableAddress();
    into.mMeshes = mMeshTable.get().addressFor();
    into.mInstances = mInstanceTable.addressFor(slot);
    into.mMaterials = mMaterialTable.addressFor(slot);
    into.mMaterialMaps = mMaterialMapTable.addressFor(slot);
    into.mUnitTransforms = mUnitTransformTable.addressFor(slot);
    into.mLayers = mLayers.get().addressFor();
    into.mMasks = mMasks.get().addressFor();
    into.mLights = tables.mLights.get().addressFor();
    into.mLightCells = tables.mLightCells.get().addressFor();
    into.mLightList = tables.mLightList.get().addressFor();
    into.mEmitters = tables.mEmitters.get().addressFor();
}

SceneBuffers::Tables::Tables(const Device& device)
    : mLights(device.getMakers(), BufferKind::HostWritten, sTableUsage, "lights")
    , mLightCells(device.getMakers(), BufferKind::HostWritten, sTableUsage, "light cells")
    , mLightList(device.getMakers(), BufferKind::HostWritten, sTableUsage, "light list")
    , mSprites(device.getMakers(), BufferKind::HostWritten, sTableCopiedFromUsage, "sprites")
    , mEmitters(device.getMakers(), BufferKind::HostWritten, sTableUsage, "emitters")
    , mPresences(device.getMakers(), BufferKind::HostWritten, sTableUsage, "presences") {}

VkDeviceSize SceneBuffers::Tables::getBytes() const {
    return mLights.get().getSize() + mLightCells.get().getSize() + mLightList.get().getSize() + mSprites.get().getSize()
        + mEmitters.get().getSize() + mPresences.get().getSize();
}

VkDeviceSize SceneBuffers::getBytes() const {
    VkDeviceSize total = mMeshTable.get().getSize() + mLayers.get().getSize() + mMasks.get().getSize()
        + mInstanceTable.getBytes() + mMaterialTable.getBytes() + mMaterialMapTable.getBytes()
        + mUnitTransformTable.getBytes();
    for (const Tables& tables : mTables.live()) {
        total += tables.getBytes();
    }

    return total;
}

VkDeviceSize SceneBuffers::getGeometryBytes() const {
    // The indices are not counted here: they are the acceleration's, which counts them
    // (`SceneAcceleration::getIndexBytes`).
    return mTexCoords.getBytes() + mExtraTexCoords.getBytes() + mColours.getBytes() + mPositions.getBytes()
        + mNormals.getBytes() + mTangents.getBytes();
}
} // namespace RtxVulkan
