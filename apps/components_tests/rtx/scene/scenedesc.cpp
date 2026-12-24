#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include <gtest/gtest.h>

#include <osg/BoundingBox>
#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <apps/components_tests/rtx/support/layers.hpp>
#include <apps/components_tests/rtx/support/sceneholds.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/misc/result.hpp>
#include <components/rtx/common/runs.hpp>
#include <components/rtx/image/formatcensus.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/mirror/lightbuilder.hpp>
#include <components/rtx/scene/deformertable.hpp>
#include <components/rtx/scene/foldedshape.hpp>
#include <components/rtx/scene/instancerecord.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/meshtable.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sceneroom.hpp>
#include <components/rtx/scene/sprite.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/rtx/scene/uvdensity.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/skinning.h>
#include <components/rtx/shaders/tangent.h>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        /// The runs a list names, as a vector a matcher can compare.
        std::vector<Rtx::Run> runs(std::span<const Rtx::Run> spans)
        {
            return std::vector<Rtx::Run>(spans.begin(), spans.end());
        }

        /// The runs of masks that arrived, in the order they did.
        std::vector<Rtx::Run> runs(std::span<const Rtx::ArrivedMask> masks)
        {
            std::vector<Rtx::Run> out;
            for (const Rtx::ArrivedMask& mask : masks)
                out.push_back(mask.mRun);
            return out;
        }

        /// What a news list names, sorted, so a set can be compared without depending on the order
        /// the sweep happened to walk its table in.
        template <class I>
        std::vector<I> sorted(std::span<const I> slots)
        {
            std::vector<I> copy(slots.begin(), slots.end());
            std::sort(copy.begin(), copy.end());
            return copy;
        }

        /// **A move carries the identity and leaves the source a fresh one**: two descriptions under one
        /// identity is what the deleted copy exists to prevent. An assignment gives the target the
        /// source's identity, and the source another that no description held.
        TEST(RtxSceneDescTest, aMoveCarriesTheIdentityAndLeavesTheSourceAFreshOne)
        {
            SceneIdentities identities;
            SceneDesc first(identities);
            const SceneIdentity carried = first.getIdentity();
            EXPECT_NE(carried, SceneIdentity{});

            SceneDesc moved(std::move(first));
            EXPECT_EQ(moved.getIdentity(), carried);
            // The test reads the moved-from object, whose state is what it checks.
            // NOLINTNEXTLINE(bugprone-use-after-move)
            EXPECT_NE(first.getIdentity(), carried) << "the source kept the identity it handed over";
            EXPECT_GT(first.getIdentity(), carried) << "the source took an identity held before";

            SceneDesc target(identities);
            const SceneIdentity replaced = target.getIdentity();
            const SceneIdentity source = first.getIdentity();
            target = std::move(first);
            EXPECT_EQ(target.getIdentity(), source);
            // The test reads the moved-from object, whose state is what it checks.
            // NOLINTNEXTLINE(bugprone-use-after-move)
            EXPECT_NE(first.getIdentity(), source);
            EXPECT_GT(first.getIdentity(), replaced) << "the source took an identity held before";
        }

        /// The order the lights come out in is the lights' own, and every field takes its turn.
        ///
        /// **What a repeated run rests on** (`orderLights` says why): the order must be total over what a
        /// light *is*. Every step below raises exactly one field and leaves every earlier one alone, so a
        /// field dropped from the comparator makes two rows equal and they come back in the opposite
        /// order. The four rows at the front are the same statement about `osg::Vec3f`'s lexicographic order.
        TEST(RtxSceneDescTest, everyFieldOfALightTakesItsTurnInTheOrder)
        {
            SceneIdentities identities;
            const osg::Vec3f one{ 1.0f, 1.0f, 1.0f };

            // Ascending, and each row names only what it raises: everything else a `Light` carries
            // starts at nothing.
            const std::array<Light, 10> ordered{
                Light{},
                Light{ .mPosition = { 0.0f, 0.0f, 1.0f } },
                Light{ .mPosition = { 0.0f, 1.0f, 0.0f } },
                Light{ .mPosition = { 1.0f, 0.0f, 0.0f } },
                Light{ .mPosition = one },
                Light{ .mPosition = one, .mIntensity = one },
                Light{ .mPosition = one, .mIntensity = one, .mReach = 1.0f },
                Light{ .mPosition = one, .mIntensity = one, .mReach = 1.0f, .mSourceRadius = 1.0f },
                Light{
                    .mPosition = one, .mIntensity = one, .mReach = 1.0f, .mSourceRadius = 1.0f, .mShadowRadius = 1.0f },
                Light{ .mPosition = one,
                    .mIntensity = one,
                    .mReach = 1.0f,
                    .mSourceRadius = 1.0f,
                    .mShadowRadius = 1.0f,
                    .mClearance = 1.0f },
            };

            // Handed over backwards, so a walk that did nothing at all would fail this.
            SceneDesc scene(identities);
            for (const auto& light : std::views::reverse(ordered))
                scene.addLight(light);

            scene.orderLights();

            ASSERT_EQ(scene.lights().size(), ordered.size());
            for (std::size_t at = 0; at < ordered.size(); ++at)
            {
                const Light& made = scene.lights()[at];
                EXPECT_EQ(made.mPosition, ordered[at].mPosition) << "position at " << at;
                EXPECT_EQ(made.mIntensity, ordered[at].mIntensity) << "intensity at " << at;
                EXPECT_EQ(made.mReach, ordered[at].mReach) << "reach at " << at;
                EXPECT_EQ(made.mSourceRadius, ordered[at].mSourceRadius) << "source radius at " << at;
                EXPECT_EQ(made.mShadowRadius, ordered[at].mShadowRadius) << "shadow radius at " << at;
                EXPECT_EQ(made.mClearance, ordered[at].mClearance) << "clearance at " << at;
            }
        }

        /// **Meshes that share their indices name one run of them**, a land cell's ground as every cell triangulates
        /// it: two quads a unit apart sharing the quad's six indices take six in the shared buffer and not twelve, and
        /// both name the run at nought; a third that keeps its own takes six more. The run stays while a sharer stands,
        /// so a sharer added after one went names it still, and goes with the last, its room a later mesh's.
        TEST(RtxSceneDescTest, meshesThatShareTheirIndicesNameOneRunOfThem)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            scene.keepDigests();
            const std::array<osg::Vec3f, 4> raised{ osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(1.0f, 0.0f, 1.0f),
                osg::Vec3f(1.0f, 1.0f, 1.0f), osg::Vec3f(0.0f, 1.0f, 1.0f) };
            const std::array<osg::Vec3f, 4> higher{ osg::Vec3f(0.0f, 0.0f, 2.0f), osg::Vec3f(1.0f, 0.0f, 2.0f),
                osg::Vec3f(1.0f, 1.0f, 2.0f), osg::Vec3f(0.0f, 1.0f, 2.0f) };
            const std::array<osg::Vec3f, 4> highest{ osg::Vec3f(0.0f, 0.0f, 3.0f), osg::Vec3f(1.0f, 0.0f, 3.0f),
                osg::Vec3f(1.0f, 1.0f, 3.0f), osg::Vec3f(0.0f, 1.0f, 3.0f) };
            const auto shared = [&](std::span<const osg::Vec3f> positions) {
                return Testing::addMesh(scene,
                    MeshArrays{ .mPositions = positions, .mIndices = Testing::sQuadIndices, .mSharedIndices = true },
                    FoldedShape{});
            };
            const MeshIndex first = shared(Testing::sUnitQuad);
            const MeshIndex second = shared(raised);
            EXPECT_EQ(scene.meshes().getIndexRuns().getEnd(), 6u);
            EXPECT_EQ(scene.meshes().getRows()[first].mIndices, scene.meshes().getRows()[second].mIndices);
            EXPECT_EQ(scene.meshes().getRows()[second].mIndices.mOffset, 0u);

            // Brought once, apart from the meshes that name it: the hand-over writes it once.
            EXPECT_TRUE(scene.meshes().getArrival(first).mIndices.empty());
            EXPECT_TRUE(scene.meshes().getArrival(second).mIndices.empty()) << "a sharer brought the run again";
            ASSERT_EQ(scene.meshes().getArrivedSharedCount(), 1u);
            EXPECT_EQ(scene.meshes().getArrivedShared(0).mRun, scene.meshes().getRows()[first].mIndices);
            EXPECT_EQ(scene.meshes().getArrivedShared(0).mIndices.size(), 6u);
            EXPECT_EQ(scene.meshes().getArrivedShared(0).mIndices[5], 3u);

            // A sharer's digest is of its indices whole, however many meshes name the run.
            EXPECT_EQ(scene.meshes().getDigest(first).mIndices, scene.meshes().getDigest(second).mIndices);
            EXPECT_NE(scene.meshes().getDigest(second).mIndices, Misc::DigestWords{});
            EXPECT_NE(scene.meshes().getDigest(first).mPositions, scene.meshes().getDigest(second).mPositions);
            EXPECT_NE(scene.meshes().getDigest(first).mTriangles, scene.meshes().getDigest(second).mTriangles);
            scene.clearArrivals();

            const MeshIndex own = Testing::addMesh(
                scene, MeshArrays{ .mPositions = higher, .mIndices = Testing::sQuadIndices }, FoldedShape{});
            EXPECT_EQ(scene.meshes().getRows()[own].mIndices.mOffset, 6u) << "a mesh that keeps its own run";

            // The run stays while a sharer stands: one gone, a new sharer names it still.
            Testing::letGoMesh(scene, first);
            const MeshIndex fourth = shared(highest);
            EXPECT_EQ(scene.meshes().getArrivedSharedCount(), 0u) << "a sharer of a run handed over brought it";
            EXPECT_EQ(scene.meshes().getRows()[fourth].mIndices.mOffset, 0u) << "the run went with one of two sharers";

            // And goes with the last: a mesh of its own takes its room.
            Testing::letGoMesh(scene, second);
            Testing::letGoMesh(scene, fourth);
            const MeshIndex after = Testing::addMesh(
                scene, MeshArrays{ .mPositions = raised, .mIndices = Testing::sQuadIndices }, FoldedShape{});
            EXPECT_EQ(scene.meshes().getRows()[after].mIndices.mOffset, 0u) << "the last sharer kept the run";
            EXPECT_EQ(scene.meshes().getArrival(after).mIndices.size(), 6u);
            scene.clearArrivals();

            // The run arrives whichever of its meshes stays: the one that made it freed before the hand-over, the
            // run is still to be written for the other; both freed, nothing of it is.
            const std::array<osg::Vec3f, 4> lowest{ osg::Vec3f(0.0f, 0.0f, -1.0f), osg::Vec3f(1.0f, 0.0f, -1.0f),
                osg::Vec3f(1.0f, 1.0f, -1.0f), osg::Vec3f(0.0f, 1.0f, -1.0f) };
            const MeshIndex maker = shared(highest);
            const MeshIndex stays = shared(lowest);
            Testing::letGoMesh(scene, maker);
            ASSERT_EQ(scene.meshes().getArrivedSharedCount(), 1u) << "the run left with the mesh that made it";
            EXPECT_EQ(scene.meshes().getArrivedShared(0).mRun, scene.meshes().getRows()[stays].mIndices);
            Testing::letGoMesh(scene, stays);
            EXPECT_EQ(scene.meshes().getArrivedSharedCount(), 0u);
        }

        TEST(RtxSceneDescTest, aMeshRemembersWhereItsVerticesWent)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            // A quad, and one a unit above it: one geometry is one mesh (`SceneDesc::addMesh`).
            const std::array<osg::Vec3f, 4> raised{ osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(1.0f, 0.0f, 1.0f),
                osg::Vec3f(1.0f, 1.0f, 1.0f), osg::Vec3f(0.0f, 1.0f, 1.0f) };
            const MeshIndex first = Testing::addQuadMesh(scene);
            const MeshIndex second = Testing::addQuadMesh(scene, raised);

            EXPECT_EQ(first, MeshIndex(0));
            EXPECT_EQ(second, MeshIndex(1));

            // Two quads: 8 vertices and 12 indices in the shared buffers, the second mesh starting
            // where the first left off.
            EXPECT_EQ(scene.meshes().getVertexRuns().getEnd(), 8u);
            EXPECT_EQ(scene.meshes().getIndexRuns().getEnd(), 12u);
            EXPECT_EQ(scene.meshes().getRows()[MeshIndex(1)].mVertices.mOffset, 4u);
            EXPECT_EQ(scene.meshes().getRows()[MeshIndex(1)].mIndices.mOffset, 6u);

            EXPECT_EQ(scene.meshes().getArrival(second).mPositions[2], osg::Vec3f(1.0f, 1.0f, 1.0f));
            EXPECT_EQ(scene.meshes().getArrival(second).mIndices[5], 3u);

            // The box, read off the vertices as they arrive: a unit quad's runs from the origin
            // to (1, 1, 0).
            EXPECT_EQ(
                scene.meshes().getRows()[first].mBounds, osg::BoundingBoxf(osg::Vec3f(), osg::Vec3f(1.0f, 1.0f, 0.0f)));

            // And whether the caller found it doubled for its back, which the scene keeps and
            // never works out for itself.
            EXPECT_FALSE(scene.meshes().getRows()[first].mShape.mSheet);

            // Added first and read after: the table grows under a span taken in the same expression.
            const MeshIndex sheet = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices },
                FoldedShape{ .mSheet = true });
            EXPECT_TRUE(scene.meshes().getRows()[sheet].mShape.mSheet);

            // The UV density its reader measured, which the row keeps (`UvDensity`): a unit quad laid over twice the
            // texture across, its first set 2 on each unit, the second it lacks read at the finest level, nought.
            const std::array coords{ osg::Vec2f(0.0f, 0.0f), osg::Vec2f(2.0f, 0.0f), osg::Vec2f(2.0f, 1.0f),
                osg::Vec2f(0.0f, 1.0f) };
            const MeshIndex laid = Testing::addMesh(
                scene, MeshArrays{ .mPositions = raised, .mTexCoords = coords, .mIndices = Testing::sQuadIndices });
            EXPECT_EQ(scene.meshes().getRows()[laid].mUvDensity, (UvDensity{ .mFirst = 2.0f, .mExtra = 0.0f }));
        }

        /// A mesh without normals or texture coordinates must still leave the attribute buffers as
        /// long as the position buffer, or every vertex after it reads someone else's normal.
        TEST(RtxSceneDescTest, theAttributeBuffersStayParallelWhenAMeshBringsNoAttributes)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            const std::array sNormals{
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
            };

            Testing::addQuadMesh(scene);
            const MeshIndex withNormals = Testing::addMesh(scene,
                MeshArrays{
                    .mPositions = Testing::sUnitQuad, .mNormals = sNormals, .mIndices = Testing::sQuadIndices });

            const MeshGeometry bare = scene.meshes().getArrival(MeshIndex(0));
            ASSERT_EQ(bare.mNormals.size(), bare.mPositions.size());
            ASSERT_EQ(bare.mTexCoords.size(), bare.mPositions.size());
            ASSERT_EQ(bare.mTangents.size(), bare.mPositions.size());
            ASSERT_EQ(bare.mColours.size(), bare.mPositions.size());

            // Packed as the tangents are: straight up is the square's middle, `0x3FFF` on both
            // coordinates, the second fifteen bits up, and the present bit over them; a mesh with
            // none holds the word nought, "the triangle's plane", and white, `0x3C00` a half.
            const MeshGeometry normalled = scene.meshes().getArrival(withNormals);
            EXPECT_EQ(normalled.mNormals[0], 0x9FFFBFFFu);
            EXPECT_EQ(Shaders::unpackNormal(normalled.mNormals[0]), osg::Vec3f(0.0f, 0.0f, 1.0f));
            EXPECT_EQ(bare.mNormals[0], 0u);
            EXPECT_EQ(bare.mTangents[3], 0u);
            EXPECT_EQ(bare.mTexCoords[3], osg::Vec2f());
            EXPECT_EQ(bare.mColours[3].mRedGreen, 0x3C003C00u);
            EXPECT_EQ(bare.mColours[3].mBlue, 0x3C00u);
        }

        /// **A colour is kept as three halves, past one and at the dark end alike**: 2.5 is `0x4100`,
        /// 0.0003 the normal half `0x0CEA` and a third `0x3555`, as `unpackHalf2x16` reads them back.
        /// Nothing is clamped: a float colour may stand past one, up to what a half holds.
        TEST(RtxSceneDescTest, aColourIsKeptAsThreeHalves)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const std::array<osg::Vec3f, 4> colours{ osg::Vec3f(2.5f, 0.0003f, 1.0f / 3.0f),
                osg::Vec3f(2.5f, 0.0003f, 1.0f / 3.0f), osg::Vec3f(2.5f, 0.0003f, 1.0f / 3.0f),
                osg::Vec3f(2.5f, 0.0003f, 1.0f / 3.0f) };
            const MeshIndex slot = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mColours = colours, .mIndices = Testing::sQuadIndices });

            const Shaders::GpuVertexColour packed = scene.meshes().getArrival(slot).mColours[0];
            EXPECT_EQ(packed.mRedGreen, 0x0CEA4100u);
            EXPECT_EQ(packed.mBlue, 0x3555u);

            // Past the largest half, 65504, a channel would be an infinity, and the colour is read as
            // white, "no tint", as one that is not a number is; just under it stays itself, `0x7BFF`.
            const std::array<osg::Vec3f, 4> past{ osg::Vec3f(1e6f, 0.0f, 0.0f), osg::Vec3f(0.0f, 65504.0f, 0.0f),
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f) };
            const MeshIndex pastSlot = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mColours = past, .mIndices = Testing::sQuadIndices });
            const std::span<const Shaders::GpuVertexColour> pastColours = scene.meshes().getArrival(pastSlot).mColours;
            EXPECT_EQ(pastColours[0].mRedGreen, 0x3C003C00u);
            EXPECT_EQ(pastColours[0].mBlue, 0x3C00u);
            EXPECT_EQ(pastColours[1].mRedGreen, 0x7BFF0000u);
        }

        /// **A file met, its bake and a chunk flattened take nothing from the heap**, in a scene made with its room:
        /// the path is kept once, in the table's own characters, which its lookup and its rows all name, and a
        /// ground's slots are a row its material indexes, where each was a node of a map and a path a string a row
        /// and a string a lookup, taken on the frame a cell arrived with hundreds of them. A path of forty-two
        /// characters, as content's run, where one a string holds in itself proved nothing; the same again finds
        /// its slot, and so does the ground's.
        TEST(RtxSceneDescTest, aFileMetAndAChunkFlattenedTakeNothingFromTheHeap)
        {
            SceneIdentities identities;
            SceneDesc scene(identities, sWorldRoom);
            TextureTable& textures = scene.textures();
            constexpr VFS::Path::NormalizedView path("textures/tx_wood_brown_shelf_corner_01.dds");
            static_assert(path.value().size() == 42);
            TextureIndex file;
            TextureIndex bake;
            TextureIndex ground;
            EXPECT_EQ(Testing::allocationsIn([&] {
                file = textures.add(path);
                bake = textures.addSpriteLight(file);
                ground = textures.addGround(MaterialIndex(40), GroundMap::Albedo);
            }),
                0u);
            ASSERT_NE(file, sNoRow);
            ASSERT_NE(bake, sNoRow);
            ASSERT_NE(ground, sNoRow);
            EXPECT_EQ(pathOf(textures.getRows()[file]), path.value());
            EXPECT_EQ(pathOf(textures.getRows()[bake]).data(), pathOf(textures.getRows()[file]).data())
                << "the bake keeps a copy of its file's path";
            EXPECT_EQ(textures.add(path), file);
            EXPECT_EQ(textures.addGround(MaterialIndex(40), GroundMap::Albedo), ground);
            EXPECT_NE(textures.addGround(MaterialIndex(40), GroundMap::Gloss), ground);
            EXPECT_NE(textures.addGround(MaterialIndex(7), GroundMap::Albedo), ground)
                << "a material below the one first met";
        }

        TEST(RtxSceneDescTest, aTextureIsAddedOnceHoweverOftenItIsAskedFor)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            constexpr VFS::Path::NormalizedView stone("textures/tx_stone_01.dds");
            constexpr VFS::Path::NormalizedView wood("textures/tx_wood_01.dds");

            EXPECT_EQ(scene.textures().add(stone), TextureIndex(0));
            EXPECT_EQ(scene.textures().add(wood), TextureIndex(1));
            EXPECT_EQ(scene.textures().add(stone), TextureIndex(0));
            EXPECT_EQ(scene.textures().getRows().size(), 2u);

            // **One file bound as data is another slot**, because the encoding is the image's
            // format, and asking again is that slot.
            const TextureIndex stoneData = scene.textures().add(stone, TextureWrap::Repeat, TextureEncoding::Data);
            EXPECT_EQ(stoneData, TextureIndex(2));
            EXPECT_EQ(scene.textures().add(stone, TextureWrap::Repeat, TextureEncoding::Data), stoneData);
            EXPECT_EQ(scene.textures().getRows()[stoneData].mEncoding, TextureEncoding::Data);
            EXPECT_EQ(scene.textures().getRows()[TextureIndex(0)].mEncoding, TextureEncoding::Colour);

            constexpr VFS::Path::NormalizedView normal("textures/tx_stone_01_n.dds");
            const TextureIndex normalOnly = scene.textures().add(normal, TextureWrap::Repeat, TextureEncoding::Normal);

            // The file leaves the lookup with its last slot of either encoding, and not before.
            TextureHold colour = scene.holdTexture(TextureIndex(0), HoldTier::Shown);
            TextureHold data = scene.holdTexture(stoneData, HoldTier::Shown);
            TextureHold normalMap = scene.holdTexture(normalOnly, HoldTier::Shown);
            scene.drop(std::move(colour));
            EXPECT_EQ(scene.textures().add(stone, TextureWrap::Repeat, TextureEncoding::Data), stoneData);
            scene.drop(std::move(data));
            EXPECT_FALSE(scene.textures().isLive(stoneData));
            EXPECT_FALSE(scene.textures().isLive(TextureIndex(0)));
            scene.drop(std::move(normalMap));
        }

        /// **A table with every slot standing refuses the next texture, and takes it once a slot
        /// goes.** The array holds `sCapacity` beside its neutral texel, and a world past that is
        /// content drawn neutral rather than a frame that stops. A texture already standing takes
        /// no slot and is still answered, and a bake is refused as a file is. **A slot that rests is
        /// freed for the next, the oldest to rest first**, before anything is refused.
        TEST(RtxSceneDescTest, aFullTextureTableRefusesTheNextTextureAndCountsIt)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            TextureTable& textures = scene.textures();

            std::vector<VFS::Path::Normalized> names;
            names.reserve(TextureTable::sCapacity + 1);
            for (std::size_t at = 0; at <= TextureTable::sCapacity; ++at)
                names.emplace_back("textures/tx_" + std::to_string(at) + ".dds");

            for (std::size_t at = 0; at < TextureTable::sCapacity; ++at)
                ASSERT_EQ(textures.add(names[at]).at(), at);

            EXPECT_EQ(textures.add(names.back()), sNoRow);
            EXPECT_EQ(textures.addGround(MaterialIndex(1), GroundMap::Albedo), sNoRow);
            EXPECT_EQ(textures.getRefused(), 2u);
            EXPECT_EQ(textures.getRoomMade(), 0u);
            EXPECT_EQ(textures.add(names[7]), TextureIndex(7)) << "a texture that stands takes no slot";

            scene.drop(scene.holdTexture(TextureIndex(7), HoldTier::Shown));
            EXPECT_EQ(textures.add(names.back()), TextureIndex(7)) << "the slot given back is the next arrival's";
            EXPECT_EQ(textures.getRefused(), 2u);
            EXPECT_EQ(textures.getRoomMade(), 1u) << "the slot freed, and not the take of it";

            // The neutral texel a refused ground layer names is no slot of the table's.
            scene.drop(scene.holdTexture(TextureIndex(Shaders::TEXTURE_NEUTRAL), HoldTier::Shown));
            EXPECT_EQ(textures.getLiveCount(), TextureTable::sCapacity);

            // Counted for the hand-over as well, which reports the limit once for all of them
            // (`handScene`), and from nought again after it.
            EXPECT_EQ(textures.getRefusedArrivals(), 2u);
            scene.clearArrivals();
            EXPECT_EQ(textures.getRefusedArrivals(), 0u);
            EXPECT_EQ(textures.getRefused(), 2u) << "the count since the table began";

            // 5 comes to rest a batch before 3, each standing, and the full table stays full.
            for (const TextureIndex resting : { TextureIndex(5), TextureIndex(3) })
            {
                textures.setStanding(resting, true);
                scene.drop(scene.holdTexture(resting, HoldTier::Shown));
                scene.compact();
            }
            EXPECT_EQ(textures.getLiveCount(), TextureTable::sCapacity);
            EXPECT_EQ(textures.getResting().getCount(), 2u);
            EXPECT_EQ(textures.getRoomMade(), 3u) << "each file that came to rest made room, though none was freed";

            EXPECT_EQ(textures.add(VFS::Path::NormalizedView("textures/tx_a.dds")), TextureIndex(5))
                << "the oldest to rest";
            EXPECT_EQ(textures.add(VFS::Path::NormalizedView("textures/tx_b.dds")), TextureIndex(3));
            EXPECT_EQ(textures.add(VFS::Path::NormalizedView("textures/tx_c.dds")), sNoRow) << "none rests now";
            EXPECT_EQ(textures.getRefused(), 3u);
            EXPECT_EQ(textures.getResting().getCount(), 0u);
            EXPECT_EQ(textures.getRoomMade(), 5u) << "the two freed for the takes, and nothing for the refusal";
            scene.compact();
            EXPECT_TRUE(textures.getFreed().empty()) << "each freed and taken over, which reads as an arrival";
            EXPECT_EQ(sorted(textures.getArrived()), (std::vector{ TextureIndex(3), TextureIndex(5) }));

            // The room made by freeing the file's own slot under another wrap, which took the file out of the
            // lookup the take then files it under.
            textures.setStanding(TextureIndex(9), true);
            scene.drop(scene.holdTexture(TextureIndex(9), HoldTier::Shown));
            EXPECT_EQ(textures.add(names[9], TextureWrap::Clamp), TextureIndex(9));
            EXPECT_EQ(Testing::findFile(textures, names[9]), TextureIndex(9));
            EXPECT_EQ(textures.add(names[9], TextureWrap::Clamp), TextureIndex(9))
                << "filed under the wrap it was taken under";
            EXPECT_EQ(textures.add(names[9], TextureWrap::Repeat), sNoRow) << "the slot it rested in is gone";
        }

        /// **The slots that rest are filed by their slots within one batch**, whatever order a sweep dropped
        /// them in, so two processes agree on which goes first; a later batch goes after; one woken before its
        /// batch is filed leaves it.
        TEST(RtxSceneDescTest, theSlotsThatRestAreFiledBySlotWithinABatch)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            TextureTable& textures = scene.textures();
            std::vector<TextureHold> holds;
            for (const VFS::Path::NormalizedView name : { VFS::Path::NormalizedView("textures/tx_0.dds"),
                     VFS::Path::NormalizedView("textures/tx_1.dds"), VFS::Path::NormalizedView("textures/tx_2.dds"),
                     VFS::Path::NormalizedView("textures/tx_3.dds"), VFS::Path::NormalizedView("textures/tx_4.dds") })
            {
                const TextureIndex slot = textures.add(name);
                textures.setStanding(slot, true);
                holds.push_back(scene.holdTexture(slot, HoldTier::Shown));
            }

            // 2, 0, 3 and 1 dropped in that order, and 3 taken again before the batch is filed.
            for (const std::size_t going : { 2u, 0u, 3u, 1u })
                scene.drop(std::move(holds[going]));
            EXPECT_EQ(textures.add(VFS::Path::NormalizedView("textures/tx_3.dds")), TextureIndex(3));
            holds[3] = scene.holdTexture(TextureIndex(3), HoldTier::Shown);
            scene.compact();
            scene.drop(std::move(holds[4]));

            // The order a full table frees them in, the oldest first, 4 filed at the tick after.
            scene.compact();
            EXPECT_EQ(textures.getResting().getCount(), 4u);
            std::vector<TextureIndex> order;
            for (TextureIndex slot = textures.getResting().first(); slot != sNoRow;
                slot = textures.getRows()[slot].mRest.mAfter)
                order.push_back(slot);
            EXPECT_EQ(order, (std::vector{ TextureIndex(0), TextureIndex(1), TextureIndex(2), TextureIndex(4) }));
            EXPECT_TRUE(textures.isLive(TextureIndex(3))) << "taken again, and no rest of it";
            scene.drop(std::move(holds[3]));
        }

        TEST(RtxSceneDescTest, theCountsAreWhatTheBuffersHold)
        {
            SceneIdentities identities;
            // Three quads at three heights, each a mesh of its own: one geometry is one mesh (`SceneDesc::addMesh`).
            const auto quadAtHeight = [](const float z) {
                return std::array<osg::Vec3f, 4>{ osg::Vec3f(0.0f, 0.0f, z), osg::Vec3f(1.0f, 0.0f, z),
                    osg::Vec3f(1.0f, 1.0f, z), osg::Vec3f(0.0f, 1.0f, z) };
            };
            const std::array<osg::Vec3f, 4> second = quadAtHeight(1.0f);
            const std::array<osg::Vec3f, 4> third = quadAtHeight(2.0f);

            SceneDesc scene(identities);
            Testing::addQuadMesh(scene);
            Testing::addQuadMesh(scene, second);

            EXPECT_EQ(scene.meshes().getTriangleCount(), 4u);
            EXPECT_EQ(scene.meshes().getRows()[MeshIndex(0)].getTriangleCount(), 2u);

            // 8 positions at 12 bytes, 8 colours at 8 and 8 texture coordinates at 8, 8 normals, 8
            // tangents and 12 indices at 4. The mesh brought neither normal, coordinate, colour nor
            // tangent and the buffers hold one apiece regardless — `MeshTable::writeVertices` says why.
            EXPECT_EQ(scene.meshes().getGeometryBytes(), 8u * 12u + 8u * 8u + 8u * 8u + 8u * 4u + 8u * 4u + 12u * 4u);

            // **The triangles are the standing meshes'**, and not the index buffer's length: one
            // quad given back leaves two, though its six indices stay in the buffer as room, and
            // the next quad into that room makes four again.
            scene.clearArrivals();
            Testing::letGoMesh(scene, MeshIndex(1));
            EXPECT_EQ(scene.meshes().getTriangleCount(), 2u) << "a freed mesh's triangles still counted";
            Testing::addQuadMesh(scene, third);
            EXPECT_EQ(scene.meshes().getTriangleCount(), 4u);
        }

        /// The cutoff a material is traced against, and which materials get traced against one.
        ///
        /// The blended case is the load-bearing one: Morrowind's foliage is drawn with `NiAlphaProperty`
        /// and no alpha test, so a renderer that only honoured the tested mode would cut nothing out.
        TEST(RtxSceneDescTest, onlyAMaterialWithAMaskToReadIsTracedAsACutout)
        {
            constexpr TextureIndex texture(3);

            const Material opaque{ .mDiffuse = texture };
            EXPECT_FALSE(opaque.getAlphaTest().cuts());
            EXPECT_FALSE(opaque.isCutout());

            const Material tested{
                .mDiffuse = texture, .mAlphaTest = { .mReference = 0.3f }, .mAlphaMode = AlphaMode::Cutout
            };
            EXPECT_EQ(tested.getAlphaTest().mReference, 0.3f);
            EXPECT_TRUE(tested.isCutout());

            // A test above nought cuts the bare texels, though its reference is nought: a cutout.
            const Material aboveNought{ .mDiffuse = texture,
                .mAlphaTest = { .mPasses = Shaders::ALPHA_PASSES_ABOVE },
                .mAlphaMode = AlphaMode::Cutout };
            EXPECT_TRUE(aboveNought.isCutout());

            const Material blended{ .mDiffuse = texture, .mAlphaMode = AlphaMode::Blend };
            EXPECT_EQ(blended.getAlphaTest().mReference, 0.5f);
            EXPECT_TRUE(blended.isCutout());

            const Material blendedWithRef{
                .mDiffuse = texture, .mAlphaTest = { .mReference = 0.8f }, .mAlphaMode = AlphaMode::Blend
            };
            EXPECT_EQ(blendedWithRef.getAlphaTest().mReference, 0.8f);

            // The mask lives in the diffuse map's alpha, so a cutoff with no map to read it from is
            // not a cutout — and marking it one would cost traversal a candidate loop that could
            // only ever say yes.
            const Material untextured{ .mAlphaMode = AlphaMode::Blend };
            EXPECT_EQ(untextured.getAlphaTest().mReference, 0.5f);
            EXPECT_FALSE(untextured.isCutout());
        }

        /// **A material reads its own row of transforms only where a map it holds stands at a unit moved apart from the
        /// diffuse's**, as a replacer's window scrolls its light on unit nought and stands its frame on unit two: the
        /// diffuse's own transform is the diffuse's unit's, and a moved unit nothing reads asks for nothing.
        TEST(RtxSceneDescTest, aMaterialReadsItsOwnTransformsOnlyAtTheUnitsAMapItHoldsIsMovedApartFromTheDiffuse)
        {
            const osg::Vec4f scrolled(1.0f, 1.0f, 0.0f, 0.25f);
            Material window{ .mDiffuse = TextureIndex(1), .mDark = TextureIndex(2), .mDarkUnit = 2 };
            EXPECT_EQ(window.getUnitsApart(), 0u);
            EXPECT_FALSE(window.readsUnitTransforms());
            EXPECT_FALSE(window.readsMapsRow());

            window.mUnitTransforms[0] = scrolled;
            EXPECT_EQ(window.getTextureTransform(), scrolled);
            EXPECT_EQ(window.getUnitsApart(), 1u << 2) << "the frame stands while the light scrolls";
            EXPECT_FALSE(window.readsUnitTransforms()) << "the frame read untransformed, as no row says otherwise";
            EXPECT_FALSE(window.readsMapsRow()) << "the material's own row says the dark map's unit is apart";

            window.mUnitTransforms[2] = scrolled;
            EXPECT_EQ(window.getUnitsApart(), 0u) << "both scroll alike, through the diffuse's";
            EXPECT_TRUE(window.readsUnitTransforms()) << "and on another set than the diffuse's, through its own row";
            EXPECT_TRUE(window.readsMapsRow());

            window.mUnitTransforms[3] = osg::Vec4f(2.0f, 2.0f, 0.0f, 0.0f);
            EXPECT_EQ(window.getUnitsApart(), 0u) << "a unit no map stands at";

            // The diffuse's unit is whichever the content bound it at.
            window.mDiffuseUnit = 3;
            EXPECT_EQ(window.getTextureTransform(), osg::Vec4f(2.0f, 2.0f, 0.0f, 0.0f));
            EXPECT_EQ(window.getUnitsApart(), 1u << 2);

            // A unit a glow stands at as well, apart from the dark map's.
            window.mEmissive = TextureIndex(3);
            window.mEmissiveUnit = 5;
            EXPECT_EQ(window.getUnitsApart(), (1u << 2) | (1u << 5));

            // A mod's maps read the row whatever their transforms.
            const Material decaled{ .mDiffuse = TextureIndex(1), .mDecal = TextureIndex(2), .mDecalUnit = 1 };
            EXPECT_EQ(decaled.getUnitsApart(), 0u);
            EXPECT_FALSE(decaled.readsUnitTransforms());
            EXPECT_TRUE(decaled.readsMapsRow());
        }

        /// A leaf card and a pane of glass carry the same alpha mode; the material's own alpha or the
        /// texture's tells them apart.
        ///
        /// **The mode says nothing about it**: a leaf is opaque wherever its painted mask is and wants a
        /// mask averaged over the ray cone, a pane is translucent everywhere and wants light attenuated as
        /// it passes, so nothing may act on the mode alone. `NifOsg::AlphaController` animates the
        /// material's alpha, so a surface can cross this line while the game runs.
        TEST(RtxSceneDescTest, theMaterialsOwnAlphaOrAMaskThatNeverClosesIsWhatTellsAPaneOfGlassFromALeaf)
        {
            constexpr TextureIndex texture(3);

            const Material leaf{ .mDiffuse = texture, .mAlphaMode = AlphaMode::Blend };
            EXPECT_FALSE(leaf.isTranslucent()) << "a painted mask on an opaque material";
            EXPECT_TRUE(leaf.isCutout()) << "and it keeps the branch it has";

            const Material pane{ .mDiffuse = texture, .mOpacity = 0.3f, .mAlphaMode = AlphaMode::Blend };
            EXPECT_TRUE(pane.isTranslucent());

            // A texture that never reaches solid on a material that is all there: the Imperial
            // lantern's glass, which peaks at 119.
            const Material lantern{
                .mDiffuse = texture, .mAlphaMode = AlphaMode::Blend, .mDiffuseAlpha = DiffuseAlpha::NeverSolid
            };
            EXPECT_TRUE(lantern.isTranslucent()) << "no mask, so the blend draws it at its alpha";
            EXPECT_NE(lantern.isTranslucent(), leaf.isTranslucent()) << "the texture's alpha decides";
            EXPECT_FALSE(lantern.isMedium()) << "a pane at an opacity of one, and no cloud";
            EXPECT_EQ(lantern.getAlphaTest().mReference, Shaders::ALPHA_PANE_CUTOFF)
                << "what its blend draws as nothing is a hole";
            EXPECT_EQ(pane.getAlphaTest().mReference, Shaders::ALPHA_PANE_CUTOFF);
            EXPECT_EQ(leaf.getAlphaTest().mReference, Shaders::ALPHA_BLEND_CUTOFF);
            EXPECT_EQ(leaf.getSoftEdgeFloor(), Shaders::ALPHA_PANE_CUTOFF) << "down to where its blend draws nothing";

            // **The leaf is soft-edged, and nothing beside it is**: the eye meets the texels its cut
            // drops by their alpha, and every other ray keeps the cut its alpha test says. A pane is see-through
            // everywhere already, and an untextured blend has no texel to read.
            EXPECT_TRUE(leaf.isSoftEdged());
            EXPECT_FALSE(pane.isSoftEdged()) << "a material alpha below one is a pane for every ray";
            EXPECT_FALSE(lantern.isSoftEdged()) << "a texture that never closes is a pane for every ray";
            EXPECT_FALSE((Material{ .mAlphaMode = AlphaMode::Blend }.isSoftEdged())) << "no texel to composite";

            // **A test of the content's own only takes texels away**: `objects.frag` discards what fails it and
            // blends the rest at its alpha, so a pane stays a pane and a mask a soft edge under one, and a test
            // that drops only what is under its reference raises the cut where it stands over the blend's.
            const Material testedWisp{ .mDiffuse = texture,
                .mAlphaTest = { .mReference = 0.3f },
                .mAlphaMode = AlphaMode::Blend,
                .mDiffuseAlpha = DiffuseAlpha::NeverSolid };
            EXPECT_TRUE(testedWisp.isTranslucent()) << "a pane under a test is a pane";
            EXPECT_EQ(testedWisp.getAlphaTest().mReference, 0.3f) << "cut at the test, which drops more";

            const Material glowCard{ .mDiffuse = texture,
                .mAlphaTest = { .mReference = 0.0f, .mPasses = Shaders::ALPHA_PASSES_ABOVE },
                .mAlphaMode = AlphaMode::Blend,
                .mDiffuseAlpha = DiffuseAlpha::NeverSolid };
            EXPECT_TRUE(glowCard.isTranslucent()) << "a glow card under `GREATER` nought, which was a solid sheet";
            EXPECT_EQ(glowCard.getAlphaTest(),
                (AlphaTest{ .mReference = Shaders::ALPHA_PANE_CUTOFF, .mPasses = Shaders::ALPHA_PASSES_ABOVE }))
                << "the test drops less than the pane's own cut, on the side it passes";

            const Material testedLeaf{
                .mDiffuse = texture, .mAlphaTest = { .mReference = 0.3f }, .mAlphaMode = AlphaMode::Blend
            };
            EXPECT_TRUE(testedLeaf.isSoftEdged()) << "a mask under a test keeps the fringe the test passes";
            EXPECT_EQ(testedLeaf.getAlphaTest(), AlphaTest{ .mReference = Shaders::ALPHA_BLEND_CUTOFF });
            EXPECT_EQ(testedLeaf.getSoftEdgeFloor(), 0.3f) << "and the eye meets nothing the test drops";
            const Material greaterLeaf{ .mDiffuse = texture,
                .mAlphaTest = { .mReference = 0.3f, .mPasses = Shaders::ALPHA_PASSES_ABOVE },
                .mAlphaMode = AlphaMode::Blend };
            EXPECT_EQ(greaterLeaf.getAlphaTest(),
                (AlphaTest{ .mReference = Shaders::ALPHA_BLEND_CUTOFF, .mPasses = Shaders::ALPHA_PASSES_ABOVE }))
                << "on the sides the content's test passes, so a texel on its floor is dropped";

            const Material highLeaf{
                .mDiffuse = texture, .mAlphaTest = { .mReference = 0.75f }, .mAlphaMode = AlphaMode::Blend
            };
            EXPECT_FALSE(highLeaf.isSoftEdged()) << "a test over the mask's cut leaves no fringe";
            EXPECT_EQ(highLeaf.getAlphaTest(), highLeaf.mAlphaTest);

            const Material keepsUnder{ .mDiffuse = texture,
                .mAlphaTest = { .mReference = 0.3f, .mPasses = Shaders::ALPHA_PASSES_BELOW },
                .mAlphaMode = AlphaMode::Blend };
            EXPECT_FALSE(keepsUnder.isSoftEdged()) << "a test that keeps what is under it folds into no cut";
            EXPECT_EQ(keepsUnder.getAlphaTest(), keepsUnder.mAlphaTest);

            const Material addsWisp{ .mDiffuse = texture,
                .mAlphaMode = AlphaMode::Blend,
                .mBlend = BlendKind::Add,
                .mDiffuseAlpha = DiffuseAlpha::NeverSolid };
            EXPECT_FALSE(addsWisp.isTranslucent()) << "an additive sheet covers nothing";
            EXPECT_FALSE((Material{ .mDiffuse = texture, .mAlphaMode = AlphaMode::Blend, .mBlend = BlendKind::Add }
                    .isSoftEdged()))
                << "nor does a soft one";

            // The mode is half of it: a faded material the content never asked to blend is drawn as
            // it was authored, and a cutout stays a cutout however faint its own alpha is.
            const Material faded{ .mDiffuse = texture, .mOpacity = 0.3f };
            EXPECT_FALSE(faded.isTranslucent()) << "opaque mode, whatever the alpha says";
            EXPECT_FALSE((Material{ .mDiffuse = texture, .mAlphaMode = AlphaMode::Cutout }.isSoftEdged()))
                << "a cutout's edge is its test's";

            const Material tested{ .mDiffuse = texture,
                .mOpacity = 0.3f,
                .mAlphaTest = { .mReference = 0.3f },
                .mAlphaMode = AlphaMode::Cutout };
            EXPECT_FALSE(tested.isTranslucent()) << "a mask the content asked to test is a mask";

            // And the texture is the other half of what tells a pane from a cloud. Neither of them
            // is a medium on its own answer: the leaf keeps its mask whatever its paint does, and
            // the pane stays a surface while its paint closes anywhere.
            EXPECT_FALSE(leaf.isMedium());
            EXPECT_FALSE(pane.isMedium());
        }

        /// A medium is a translucent material whose paint never closes, and it takes both.
        ///
        /// **The two facts are independent.** A leaf card has paint that reaches solid but does not blend,
        /// so it stays a mask; stained glass blends and has lead came in it, so something stops on it; a
        /// cloud has neither. A material with no diffuse map at all is an untextured pane: a surface.
        TEST(RtxSceneDescTest, aMediumIsBlendedEverywhereAndPaintedSolidNowhere)
        {
            constexpr TextureIndex texture(3);
            constexpr float faint = 0.3f;

            const Material cloud{ .mDiffuse = texture,
                .mOpacity = faint,
                .mAlphaMode = AlphaMode::Blend,
                .mDiffuseAlpha = DiffuseAlpha::NeverSolid };
            EXPECT_TRUE(cloud.isMedium());
            EXPECT_TRUE(cloud.getTraversed().mMedium) << "and the placements wearing it are told";

            const Material stained{ .mDiffuse = texture, .mOpacity = faint, .mAlphaMode = AlphaMode::Blend };
            EXPECT_FALSE(stained.isMedium()) << "paint that closes is something to stop on";

            const Material lantern{
                .mDiffuse = texture, .mAlphaMode = AlphaMode::Blend, .mDiffuseAlpha = DiffuseAlpha::NeverSolid
            };
            EXPECT_FALSE(lantern.isMedium()) << "a material that is all there is a pane, whatever its paint does";

            const Material glass{ .mOpacity = faint, .mAlphaMode = AlphaMode::Blend };
            EXPECT_FALSE(glass.isMedium()) << "no map to have measured";
        }

        /// One rig with a still mesh beside two skinned ones, the shape all three tests below are about:
        /// rows written at the wrong offset would land in a neighbour's, and a static neighbour must not
        /// be in the deforming mesh's bind run.
        class RtxSkinnedMeshTest : public ::testing::Test
        {
        protected:
            /// An upward normal per corner, so a pose that rewrote one would be read. Outliving every
            /// mesh made of it, because `MeshArrays` holds spans and `addMesh` copies from them.
            inline static const std::array<osg::Vec3f, 4> sUpward{
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f),
            };

            /// The first skin brings the rig; every one after stands on it.
            DeformedMesh addFirstSkin() { return Testing::addOneBoneBody(mScene, quad()); }
            MeshIndex addSkin() { return addQuad(mRig); }

            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities };
            MeshIndex mStill = Testing::addMesh(mScene, quad());
            DeformedMesh mFirst = addFirstSkin();
            DeformerIndex mRig = mFirst.mDeformer;
            MeshIndex mMoving = mFirst.mMesh;
            MeshIndex mOther = addSkin();

            const std::array<Shaders::GpuBone, 1> mAtFive{ Testing::boneUp(5.0f) };
            const std::array<Shaders::GpuBone, 1> mAtSeven{ Testing::boneUp(7.0f) };
            const osg::BoundingBoxf mReach{ osg::Vec3f(0.0f, 0.0f, 5.0f), osg::Vec3f(1.0f, 1.0f, 5.0f) };

        private:
            static MeshArrays quad()
            {
                return MeshArrays{
                    .mPositions = Testing::sUnitQuad, .mNormals = sUpward, .mIndices = Testing::sQuadIndices
                };
            }

            MeshIndex addQuad(DeformerIndex deformer) { return Testing::addMesh(mScene, quad(), {}, deformer); }
        };

        /// A rig and the meshes on it arrive with the tables they name, and the still one is in none
        /// of them.
        TEST_F(RtxSkinnedMeshTest, aRigAndTheMeshesOnItArriveWithTheTablesTheyName)
        {
            EXPECT_TRUE(mScene.meshes().getDeformed().empty()) << "nothing has been posed yet";

            // The rig's tables: four run words and one influence, and one bone per mesh on it.
            ASSERT_EQ(mScene.deformers().getRows().size(), 1u);
            EXPECT_EQ(vertexCountOf(mScene.deformers().getRows()[mRig]), 4u);
            EXPECT_EQ(std::get<Rig>(mScene.deformers().getRows()[mRig].mBy).mBones, 1u);
            EXPECT_EQ(mScene.deformers().getHolds(mRig), 2u);
            EXPECT_EQ(mScene.deformers().getRuns().size(), 4u);
            EXPECT_EQ(mScene.deformers().getInfluences().size(), 1u);
            EXPECT_EQ(mScene.deformers().getArrived().size(), 1u);

            // The still mesh has no bind run and no rows; the two skinned ones have one apiece,
            // laid end to end.
            EXPECT_EQ(mScene.deformers().kindOf(mScene.meshes().getRows()[mStill]), Deform::None);
            EXPECT_FALSE(mScene.meshes().getRows()[mStill].mDeformed.has_value());
            EXPECT_EQ(mScene.deformers().kindOf(mScene.meshes().getRows()[mMoving]), Deform::Rig);
            EXPECT_EQ(mScene.meshes().getRows()[mMoving].mDeformed.value().mDeformer, mRig);
            EXPECT_EQ(mScene.meshes().getRows()[mMoving].mDeformed.value().mBindOffset, 0u);
            EXPECT_EQ(mScene.meshes().getRows()[mOther].mDeformed.value().mBindOffset, 4u);
            EXPECT_EQ(mScene.deformers().getBindVertexCount(), 8u) << "the bind table holds the skinned meshes alone";
            EXPECT_EQ(mScene.meshes().getRows()[mMoving].mDeformed.value().mPoseOffset, 0u);
            EXPECT_EQ(mScene.meshes().getRows()[mOther].mDeformed.value().mPoseOffset, 6u)
                << "three words the skin's transform and three a bone";
            EXPECT_EQ(mScene.deformers().getPoses().size(), 12u) << "one bone a mesh, and its transform";
        }

        /// A pose is rows and never vertices, and it names its mesh once a frame it moves.
        TEST_F(RtxSkinnedMeshTest, aPoseNamesItsMeshOncePerFrameAndLeavesEveryVertexAlone)
        {
            // **The first pose names the mesh whatever it is**, and a second in the same frame is
            // the same structure to refit.
            Testing::poseRig(mScene, mMoving, mAtFive, mReach);
            Testing::poseRig(mScene, mMoving, mAtFive, mReach);

            ASSERT_EQ(mScene.meshes().getDeformed().size(), 1u) << "twice in a frame is one structure to refit";
            EXPECT_TRUE(mScene.meshes().getRows()[mMoving].mDeformed.value().mPosed);
            EXPECT_FALSE(mScene.meshes().getRows()[mOther].mDeformed.value().mPosed);
            EXPECT_EQ(mScene.meshes().getDeformed()[0], mMoving);
            EXPECT_EQ(boneAt(mScene.getMeshPose(mMoving), 0).mRows[2], osg::Vec4f(0.0f, 0.0f, 1.0f, 5.0f));
            EXPECT_EQ(mScene.meshes().getRows()[mMoving].mBounds, mReach)
                << "the reach is the caller's and not the bind's";

            // The bind pose stays where it arrived, and so does everything beside it.
            EXPECT_EQ(mScene.meshes().getVertexRuns().getEnd(), 12u);
            EXPECT_EQ(mScene.meshes().getRows()[mMoving].mVertices.mOffset, 4u);
            EXPECT_EQ(mScene.meshes().getArrival(mMoving).mPositions[2], osg::Vec3f(1.0f, 1.0f, 0.0f));
            EXPECT_EQ(mScene.meshes().getArrival(mStill).mPositions[2], osg::Vec3f(1.0f, 1.0f, 0.0f));
            EXPECT_EQ(boneAt(mScene.getMeshPose(mOther), 0), Shaders::GpuBone{})
                << "the neighbour's rows are untouched";

            // The list is a frame's worth, so it goes when the frame's placements do.
            mScene.clearPlacement();
            EXPECT_TRUE(mScene.meshes().getDeformed().empty());
            EXPECT_EQ(mScene.meshes().getRows().size(), 3u) << "clearing where things are keeps what they are";

            // **A pose that did not change names nothing.** The walk poses every rig it meets and
            // cannot tell which of them the engine animated; the scene can, by looking.
            Testing::poseRig(mScene, mMoving, mAtFive, mReach);
            EXPECT_TRUE(mScene.meshes().getDeformed().empty()) << "an unchanged pose named a structure to refit";

            Testing::poseRig(mScene, mMoving, mAtSeven, mReach);
            Testing::poseRig(mScene, mOther, mAtFive, mReach);
            EXPECT_EQ(sorted(mScene.meshes().getDeformed()), (std::vector{ mMoving, mOther }));
            EXPECT_EQ(boneAt(mScene.getMeshPose(mMoving), 0).mRows[2], osg::Vec4f(0.0f, 0.0f, 1.0f, 7.0f));
            EXPECT_EQ(boneAt(mScene.getMeshPose(mOther), 0).mRows[2], osg::Vec4f(0.0f, 0.0f, 1.0f, 5.0f));

            // **A mesh that stands holds no pose**, to write or to read.
            Testing::expectAssertDies(
                [&] { Testing::poseRig(mScene, mStill, mAtFive, mReach); }, "a pose for a mesh nothing deforms");
            Testing::expectAssertDies(
                [&] { std::ignore = mScene.getMeshPose(mStill); }, "the pose of a mesh nothing deforms");
        }

        /// **The rig goes with the last mesh on it, and not before.** Freeing one of the two gives
        /// its bind run and its rows back and leaves the rig standing; freeing the other frees the
        /// rig, and the next skin to arrive takes its slot and its runs.
        TEST_F(RtxSkinnedMeshTest, aRigGoesWithTheLastMeshOnItAndTheNextSkinTakesItsSlot)
        {
            Testing::poseRig(mScene, mMoving, mAtFive, mReach);
            Testing::poseRig(mScene, mOther, mAtFive, mReach);
            mScene.clearArrivals();

            Testing::letGoMesh(mScene, mMoving);
            mScene.compact();
            EXPECT_FALSE(mScene.meshes().getRows()[mMoving].mDeformed.has_value())
                << "a slot given back still names the rig it stood on";
            EXPECT_EQ(mScene.deformers().getHolds(mRig), 1u);
            EXPECT_EQ(vertexCountOf(mScene.deformers().getRows()[mRig]), 4u) << "a rig with a mesh on it stays";
            EXPECT_EQ(
                std::vector<MeshIndex>(mScene.meshes().getDeformed().begin(), mScene.meshes().getDeformed().end()),
                (std::vector{ mOther }))
                << "the freed slot left the list and the survivor stayed where it was named";

            Testing::letGoMesh(mScene, mOther);
            mScene.compact();
            EXPECT_EQ(mScene.deformers().getHolds(mRig), 0u);
            EXPECT_EQ(vertexCountOf(mScene.deformers().getRows()[mRig]), 0u) << "a rig nothing stands on is free";
            EXPECT_EQ(mScene.deformers().getRows()[mRig], Deformer{}) << "a slot given back is a rig of nothing";
            EXPECT_TRUE(mScene.deformers().getArrived().empty());
            EXPECT_TRUE(mScene.meshes().getDeformed().empty()) << "a slot given back still named a structure to refit";

            // The next skin brings its rig, which takes the freed slot and runs; its mesh is `mMoving`
            // and not `mOther` because `Rtx::SlotRows` answers with the lowest free slot, so which of
            // the two arrives next is not the sweep's to decide.
            const DeformedMesh next = addFirstSkin();
            EXPECT_EQ(next.mDeformer, mRig) << "the freed rig slot is the one handed out";
            EXPECT_EQ(mScene.deformers().getRuns().size(), 4u) << "the freed run is the one handed out";
            EXPECT_EQ(sorted(mScene.deformers().getArrived()), (std::vector{ mRig }));

            const MeshIndex back = next.mMesh;
            EXPECT_EQ(back, mMoving) << "the freed mesh slot is the one handed out";
            EXPECT_EQ(mScene.meshes().getRows()[back].mDeformed.value().mBindOffset, 0u)
                << "the freed bind run is the one handed out";
            EXPECT_EQ(mScene.deformers().getBindVertexCount(), 4u)
                << "both runs went, so the table reaches only as far as this one";
            EXPECT_EQ(boneAt(mScene.getMeshPose(back), 0), Shaders::GpuBone{}) << "a reused pose run holds no old pose";

            Testing::poseRig(mScene, back, mAtFive, mReach);
            EXPECT_EQ(sorted(mScene.meshes().getDeformed()), (std::vector{ back }))
                << "a reused slot's first pose names it";
        }

        /// **A rig slot goes back onto a heap and not onto a stack**, which one freed slot cannot tell.
        /// Rigs are given back in their *meshes'* order: the first rig has a second mesh after the
        /// second rig's only one, so the free list is handed `1` and then `0`. `Rtx::SlotRows` answers
        /// with the lowest, so the next rig lands in slot 0; a stack would answer with slot 1.
        TEST(RtxSceneDescTest, aFreedRigSlotIsHandedOutLowestFirstHoweverItsMeshesWent)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshArrays quad{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices };

            const DeformedMesh first = Testing::addOneBoneBody(scene, quad);
            const DeformedMesh second = Testing::addOneBoneBody(scene, quad);
            ASSERT_EQ(first.mDeformer, DeformerIndex(0));
            ASSERT_EQ(second.mDeformer, DeformerIndex(1));

            // The last mesh on the first rig is the highest mesh slot, which is what makes letting go
            // in slot order free the two rigs in the order that catches this.
            const MeshIndex late = Testing::addMesh(scene, quad, {}, first.mDeformer);
            ASSERT_LT(second.mMesh, late);

            for (const MeshIndex mesh : { first.mMesh, second.mMesh, late })
                Testing::letGoMesh(scene, mesh);
            ASSERT_EQ(scene.deformers().getHolds(first.mDeformer), 0u);
            ASSERT_EQ(scene.deformers().getHolds(second.mDeformer), 0u);

            // **Read after two removals**, settled by the hand-over's compact: a set with a removal
            // outstanding refuses to answer at all.
            scene.compact();
            EXPECT_TRUE(scene.deformers().getArrived().empty()) << "both arrivals left with their rigs";

            EXPECT_EQ(Testing::addOneBoneBody(scene, quad).mDeformer, first.mDeformer)
                << "the lowest free rig slot, and not the last one given back";
            EXPECT_EQ(Testing::addOneBoneBody(scene, quad).mDeformer, second.mDeformer) << "then the one above it";
        }

        /// **A static mesh is the one its content is, and rests while residency stands its structure**
        /// (`docs/architecture.md`, "One residency policy for the content"). Two quads of one geometry are one mesh;
        /// another shape is another. A quad residency says stands rests when nothing holds it, and the same geometry
        /// added again is that mesh, taken back with nothing arriving; one that stands nothing is freed, and so is one
        /// that rests once residency stops standing it. A mesh that deforms is filed under no key.
        TEST(RtxSceneDescTest, aStaticMeshIsItsContentAndRests)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const std::array<osg::Vec3f, 4> raised = Testing::unitQuadAt(1.0f);
            const MeshIndex quad = Testing::addQuadMesh(scene);
            EXPECT_EQ(Testing::addQuadMesh(scene), quad) << "one geometry made two meshes";
            const MeshIndex other = Testing::addQuadMesh(scene, raised);
            EXPECT_NE(other, quad);
            const MeshIndex sheet = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices },
                FoldedShape{ .mSheet = true });
            EXPECT_NE(sheet, quad) << "the shape is part of what a mesh is";

            scene.standMesh(quad, true);
            scene.clearArrivals();
            Testing::letGoMesh(scene, quad);
            Testing::letGoMesh(scene, other);
            scene.compact();
            EXPECT_TRUE(scene.meshes().isLive(quad)) << "a mesh residency stands was freed";
            EXPECT_TRUE(scene.meshes().getRows()[quad].mRest.mResting);
            EXPECT_FALSE(scene.meshes().isLive(other)) << "a mesh residency stands nothing of rested";
            EXPECT_EQ(scene.meshes().getResting().getCount(), 1u);
            // What it rests in the runs is the quad's 4 vertices and 6 indices, the one never stood holding none.
            EXPECT_EQ(scene.meshes().getRestingGeometry().mVertices, 4u);
            EXPECT_EQ(scene.meshes().getRestingGeometry().mIndices, 6u);

            // Taken back: the same mesh, nothing arriving, nothing resting of it.
            scene.clearArrivals();
            EXPECT_EQ(Testing::addQuadMesh(scene), quad);
            EXPECT_TRUE(scene.meshes().getArrived().empty()) << "a mesh taken back from rest arrived again";
            EXPECT_EQ(scene.meshes().getResting().getCount(), 0u);
            EXPECT_EQ(scene.meshes().getRestingGeometry().mVertices, 0u) << "a mesh taken back still rests its runs";
            Testing::letGoMesh(scene, quad);
            scene.compact();
            ASSERT_TRUE(scene.meshes().getRows()[quad].mRest.mResting);

            // Residency stops standing it: freed from its rest, its runs with it.
            scene.standMesh(quad, false);
            EXPECT_FALSE(scene.meshes().isLive(quad));
            EXPECT_FALSE(scene.meshes().getRows()[quad].mRest.mResting);
            EXPECT_EQ(scene.meshes().getResting().getCount(), 0u);
            EXPECT_EQ(scene.meshes().getRestingGeometry().mVertices, 0u)
                << "a mesh freed from rest still rests its runs";
            EXPECT_EQ(scene.meshes().getRestingGeometry().mIndices, 0u);

            const DeformedMesh body = Testing::addOneBoneBody(
                scene, MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices });
            EXPECT_FALSE(scene.meshes().getRows()[body.mMesh].mKey.has_value()) << "a body was filed under a key";
        }

        /// **A slot built anew stands nothing**, of any table (`SceneDesc::standNothing`): a mesh and a texture
        /// residency stood, resting, are freed, and nothing rests after; and a mesh and a texture still held are
        /// said to stand nothing, so each let go of after is freed, where the old build's word left it resting with
        /// nothing on the device behind it.
        TEST(RtxSceneDescTest, everyRestingRowIsFreedForASlotBuiltAnew)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex quad = Testing::addQuadMesh(scene);
            scene.standMesh(quad, true);
            Testing::letGoMesh(scene, quad);
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->setFileName("textures/a.dds");
            TextureHold held = scene.takeTexture(HoldTier::Shown, VFS::Path::NormalizedView("textures/a.dds"), *image);
            const TextureIndex texture = held.get();
            scene.standTexture(texture, true);
            scene.drop(std::move(held));
            scene.compact();
            ASSERT_EQ(scene.meshes().getResting().getCount(), 1u);
            ASSERT_EQ(scene.textures().getResting().getCount(), 1u);

            const MeshIndex heldQuad = Testing::addQuadMesh(scene, Testing::unitQuadAt(1.0f));
            scene.standMesh(heldQuad, true);
            osg::ref_ptr<osg::Image> other = new osg::Image;
            other->setFileName("textures/b.dds");
            TextureHold heldTexture
                = scene.takeTexture(HoldTier::Shown, VFS::Path::NormalizedView("textures/b.dds"), *other);
            const TextureIndex standing = heldTexture.get();
            scene.standTexture(standing, true);

            scene.standNothing();
            EXPECT_EQ(scene.meshes().getResting().getCount(), 0u);
            EXPECT_EQ(scene.textures().getResting().getCount(), 0u);
            EXPECT_FALSE(scene.meshes().isLive(quad));
            EXPECT_FALSE(scene.textures().isLive(texture));
            EXPECT_FALSE(scene.meshes().getRows()[heldQuad].mStands);
            EXPECT_FALSE(scene.textures().getRows()[standing].mStands);

            Testing::letGoMesh(scene, heldQuad);
            scene.drop(std::move(heldTexture));
            scene.compact();
            EXPECT_FALSE(scene.meshes().isLive(heldQuad)) << "rested, the device standing nothing of it";
            EXPECT_FALSE(scene.textures().isLive(standing));
            EXPECT_EQ(scene.meshes().getResting().getCount(), 0u);
            EXPECT_EQ(scene.textures().getResting().getCount(), 0u);
        }

        /// **What rests is bounded by what is held, the oldest freed first, a bounded number a call**
        /// (`SceneDesc::boundResting`): six meshes resting beside two held are freed oldest first, the lowest slots
        /// filed first, until no more rest than are held: four freed, two left resting beside the two held. A table at
        /// its bound frees nothing, and past `sRestingReleasedMost` over it a call frees that many and no more.
        TEST(RtxSceneDescTest, whatRestsIsBoundedByWhatIsHeldOldestFirst)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            std::vector<MeshIndex> meshes;
            for (std::int32_t at = 0; at < 8; ++at)
            {
                meshes.push_back(Testing::addQuadMesh(scene, Testing::unitQuadAt(static_cast<float>(at))));
                scene.standMesh(meshes.back(), true);
            }
            for (std::size_t at = 0; at < 6; ++at)
                Testing::letGoMesh(scene, meshes[at]);
            scene.compact();
            ASSERT_EQ(scene.meshes().getResting().getCount(), 6u);
            ASSERT_EQ(scene.meshes().getLiveCount(), 8u);

            scene.boundResting();
            EXPECT_EQ(scene.meshes().getResting().getCount(), 2u);
            EXPECT_EQ(scene.meshes().getLiveCount(), 4u);
            for (std::size_t at = 0; at < 4; ++at)
                EXPECT_FALSE(scene.meshes().isLive(meshes[at])) << "the oldest, " << at << ", was kept";
            for (std::size_t at = 4; at < 8; ++at)
                EXPECT_TRUE(scene.meshes().isLive(meshes[at])) << at << " was freed before an older one";

            scene.boundResting();
            EXPECT_EQ(scene.meshes().getResting().getCount(), 2u) << "a table at its bound freed a row";

            // Past the most a call frees: one held, sRestingReleasedMost + 3 resting, so the bound wants all but one
            // gone and a call frees sRestingReleasedMost of them.
            SceneDesc many(identities);
            constexpr std::size_t resting = SceneDesc::sRestingReleasedMost + 3;
            std::vector<MeshIndex> rows;
            for (std::size_t at = 0; at <= resting; ++at)
            {
                rows.push_back(Testing::addQuadMesh(many, Testing::unitQuadAt(static_cast<float>(at))));
                many.standMesh(rows.back(), true);
            }
            for (std::size_t at = 0; at < resting; ++at)
                Testing::letGoMesh(many, rows[at]);
            many.compact();
            many.boundResting();
            EXPECT_EQ(many.meshes().getResting().getCount(), resting - SceneDesc::sRestingReleasedMost);
            many.boundResting();
            EXPECT_EQ(many.meshes().getResting().getCount(), 1u) << "the next call goes on to the bound";
        }

        /// **A file a sprite's light bake is made from stays while the bake does**: with the fire's file and another
        /// resting beside the bake alone held, the bound frees the other, though the fire's file rested first, and
        /// frees the fire's once the bake goes; a bake whose source went would be refused for good.
        ///
        /// **A file that rests keeps nothing of its image, its format among it**, and reads the format again from the
        /// image it wakes with: four bytes a texel read as a colour, counted in the census while the host holds it.
        ///
        /// **A bake names its file once the file's slot went**: a source the device never stood is freed with its
        /// last holder, and the path stands for the bake, and for the file taken again, until both let go.
        TEST(RtxSceneDescTest, aBakesSourceRestsUntilTheBakeGoes)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            std::vector<osg::ref_ptr<osg::Image>> images;
            const auto rested = [&](const char* path) {
                const osg::ref_ptr<osg::Image>& image = images.emplace_back(Testing::makeImage(path, 2, 2));
                TextureHold held = scene.takeTexture(HoldTier::Shown, VFS::Path::NormalizedView(path), *image);
                const TextureIndex texture = held.get();
                scene.standTexture(texture, true);
                return std::pair{ texture, std::move(held) };
            };
            auto [fire, fireHold] = rested("textures/fire.dds");
            ReadingHold bake = scene.holdReading(scene.textures().addSpriteLight(fire));
            EXPECT_EQ(nameOf(scene.textures().getRows()[bake.get()]), "the light of textures/fire.dds");
            auto [other, otherHold] = rested("textures/other.dds");

            const auto fileOf = [&](const TextureIndex slot) -> const FileTexture& {
                return std::get<FileTexture>(scene.textures().getRows()[slot].mSource);
            };
            const FormatCount& counted
                = scene.textures().getFormats().mMet[static_cast<std::size_t>(TextureFormat::Rgba8Srgb)];
            EXPECT_EQ(fileOf(fire).mFormat, TextureFormat::Rgba8Srgb);
            EXPECT_EQ(counted.mMet, 2u);

            scene.drop(std::move(fireHold));
            scene.drop(std::move(otherHold));
            scene.compact();
            ASSERT_EQ(scene.textures().getResting().getCount(), 2u);
            EXPECT_EQ(fileOf(fire).mImage, nullptr);
            EXPECT_EQ(fileOf(fire).mFormat, TextureFormat::Unnamed) << "a format kept of an image let go";
            EXPECT_EQ(counted.mMet, 0u);

            TextureHold woken
                = scene.takeTexture(HoldTier::Shown, VFS::Path::NormalizedView("textures/other.dds"), *images[1]);
            ASSERT_EQ(woken.get(), other);
            EXPECT_EQ(fileOf(other).mFormat, TextureFormat::Rgba8Srgb) << "the image it woke with, unread";
            EXPECT_EQ(counted.mMet, 1u);
            scene.drop(std::move(woken));
            scene.compact();
            ASSERT_EQ(scene.textures().getResting().getCount(), 2u);

            scene.boundResting();
            EXPECT_TRUE(scene.textures().isLive(fire)) << "the bake's source was freed under it";
            EXPECT_FALSE(scene.textures().isLive(other));

            scene.drop(std::move(bake));
            scene.boundResting();
            EXPECT_FALSE(scene.textures().isLive(fire)) << "the source outlived its bake past the bound";

            // The device stands nothing of this one, so its slot goes with its holder and not to rest.
            constexpr VFS::Path::NormalizedView smoke("textures/tx_smoke_of_a_long_enough_name.dds");
            TextureHold source = scene.holdTexture(scene.textures().add(smoke), HoldTier::Shown);
            const TextureIndex sourceSlot = source.get();
            ReadingHold light = scene.holdReading(scene.textures().addSpriteLight(sourceSlot));
            scene.drop(std::move(source));
            ASSERT_FALSE(scene.textures().isLive(sourceSlot));
            EXPECT_EQ(nameOf(scene.textures().getRows()[light.get()]),
                "the light of textures/tx_smoke_of_a_long_enough_name.dds")
                << "the bake's name went with its source";

            TextureHold again = scene.holdTexture(scene.textures().add(smoke), HoldTier::Shown);
            EXPECT_EQ(pathOf(scene.textures().getRows()[again.get()]).data(),
                pathOf(scene.textures().getRows()[light.get()]).data())
                << "a path a bake still names was kept a second time";
            scene.drop(std::move(light));
            EXPECT_EQ(pathOf(scene.textures().getRows()[again.get()]), smoke.value())
                << "the path went with the bake, under the file";
            scene.drop(std::move(again));
        }

        /// **Every table hands out its lowest free slot, however its slots were given back**
        /// (`Rtx::SlotRows`). A slot is the custom index a hit reads and the row a material is looked up
        /// in, and the top-level structure is built in slot order, so which free slot an arrival takes
        /// must be a function of what is standing, never of the order a sweep dropped in.
        /// Three orders on each table, because "lowest" and "last freed" agree wherever the frees run upwards.
        TEST(RtxSceneDescTest, everyTableHandsOutItsLowestFreeSlotHoweverTheSlotsWereFreed)
        {
            SceneIdentities identities;
            constexpr std::uint32_t sFilled = 5;
            using Taken = std::array<std::uint32_t, 4>;
            using Order = std::array<std::uint32_t, 3>;

            constexpr std::array<const char*, sFilled + std::tuple_size_v<Taken>> sTextures{ "textures/a.dds",
                "textures/b.dds", "textures/c.dds", "textures/d.dds", "textures/e.dds", "textures/f.dds",
                "textures/g.dds", "textures/h.dds", "textures/i.dds" };
            const auto textures = [&](const Order& order) {
                SceneDesc scene(identities);
                Testing::SceneHolds holds(scene);
                std::size_t named = 0;
                const auto add = [&] {
                    return holds.texture(scene.textures().add(VFS::Path::NormalizedView(sTextures[named++])));
                };
                for (std::uint32_t at = 0; at < sFilled; ++at)
                    EXPECT_EQ(add(), TextureIndex(at)) << "a fresh table appends";
                for (const std::uint32_t slot : order)
                    holds.dropTexture(TextureIndex(slot));
                Taken taken{};
                for (std::uint32_t& slot : taken)
                    slot = add().at();
                return taken;
            };

            // Each at a height of its own, so none is the same mesh as another (`SceneDesc::addMesh`).
            const auto meshes = [&identities](const Order& order) {
                SceneDesc scene(identities);
                float height = 0.0f;
                const auto add = [&] {
                    height += 1.0f;
                    const std::array<osg::Vec3f, 4> corners{ osg::Vec3f(0.0f, 0.0f, height),
                        osg::Vec3f(1.0f, 0.0f, height), osg::Vec3f(1.0f, 1.0f, height),
                        osg::Vec3f(0.0f, 1.0f, height) };
                    return Testing::addQuadMesh(scene, corners);
                };
                for (std::uint32_t at = 0; at < sFilled; ++at)
                    EXPECT_EQ(add(), MeshIndex(at)) << "a fresh table appends";
                for (const std::uint32_t slot : order)
                    Testing::letGoMesh(scene, MeshIndex(slot));
                Taken taken{};
                for (std::uint32_t& slot : taken)
                    slot = add().at();
                return taken;
            };

            // Each of its own threshold, so none is the same material as another.
            const auto materials = [&identities](const Order& order) {
                SceneDesc scene(identities);
                float reference = 0.0f;
                const auto add = [&] {
                    reference += 1.0f / 16.0f;
                    return scene.addMaterial(Material{ .mAlphaTest = { .mReference = reference } });
                };
                for (std::uint32_t at = 0; at < sFilled; ++at)
                    EXPECT_EQ(add(), MaterialIndex(at)) << "a fresh table appends";
                for (const std::uint32_t slot : order)
                    Testing::letGoMaterial(scene, MaterialIndex(slot));
                Taken taken{};
                for (std::uint32_t& slot : taken)
                    slot = add().at();
                return taken;
            };

            const auto placements = [&identities](const Order& order) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addQuadMesh(scene);
                for (std::uint32_t at = 0; at < sFilled; ++at)
                    EXPECT_EQ(scene.addInstance(MeshInstance{ .mMesh = mesh }), PlacementIndex(at))
                        << "a fresh table appends";
                for (const std::uint32_t slot : order)
                    scene.dropInstance(PlacementIndex(slot), Stander::Walk);
                Taken taken{};
                for (std::uint32_t& slot : taken)
                    slot = scene.addInstance(MeshInstance{ .mMesh = mesh }).at();
                return taken;
            };

            // Three of five given back: the lowest of them first, then the next, then the last, and
            // then the slot past the end.
            const Taken expected{ 0, 2, 3, sFilled };
            for (const Order& order : { Order{ 0, 2, 3 }, Order{ 3, 2, 0 }, Order{ 2, 0, 3 } })
            {
                const std::string freed = std::format("freed {}, {}, {}", order[0], order[1], order[2]);
                EXPECT_EQ(textures(order), expected) << "textures " << freed;
                EXPECT_EQ(meshes(order), expected) << "meshes " << freed;
                EXPECT_EQ(materials(order), expected) << "materials " << freed;
                EXPECT_EQ(placements(order), expected) << "placements " << freed;
            }
        }

        /// **A scene opened at a room fills it without moving a row**, as its backend's tables are made
        /// at the same room: a host table that outgrows its room copies every row on the frame a cell
        /// arrives. Four of each against a room of four stay put; the fifth placement and texture move
        /// them, and a scene opened at nought moves its rows on the second placement already.
        TEST(RtxSceneDescTest, aSceneOpenedAtARoomFillsItWithoutMovingARow)
        {
            SceneIdentities identities;
            constexpr SceneRoom room{ .mPlacements = 4, .mMeshes = 4, .mMaterials = 4, .mTextures = 4 };
            SceneDesc scene(identities, room);

            const void* const placementRows = scene.placements().getRows().items().data();
            const void* const meshRows = scene.meshes().getRows().items().data();
            const void* const materialRows = scene.materials().getRows().items().data();
            const void* const textureRows = scene.textures().getRows().items().data();

            constexpr std::array<const char*, 5> paths
                = { "textures/a.dds", "textures/b.dds", "textures/c.dds", "textures/d.dds", "textures/e.dds" };
            std::array<MeshIndex, 4> meshes{};
            for (std::size_t at = 0; at < meshes.size(); ++at)
            {
                meshes[at] = Testing::addQuadMesh(scene);
                scene.addMaterial(Material{ .mAlphaTest = { .mReference = 0.125f * static_cast<float>(at + 1) } });
                ASSERT_NE(scene.textures().add(VFS::Path::NormalizedView(paths[at])), sNoRow);
            }
            for (const MeshIndex mesh : meshes)
                scene.addInstance(MeshInstance{ .mMesh = mesh });

            ASSERT_EQ(scene.placements().getRows().size(), 4u);
            ASSERT_EQ(scene.textures().getRows().size(), 4u);
            EXPECT_EQ(scene.placements().getRows().items().data(), placementRows);
            EXPECT_EQ(scene.meshes().getRows().items().data(), meshRows);
            EXPECT_EQ(scene.materials().getRows().items().data(), materialRows);
            EXPECT_EQ(scene.textures().getRows().items().data(), textureRows);

            scene.addInstance(MeshInstance{ .mMesh = meshes[0] });
            EXPECT_NE(scene.placements().getRows().items().data(), placementRows) << "a fifth row fit a room of four";
            ASSERT_NE(scene.textures().add(VFS::Path::NormalizedView(paths[4])), sNoRow);
            EXPECT_NE(scene.textures().getRows().items().data(), textureRows) << "a fifth texture fit a room of four";

            EXPECT_EQ(sWorldRoom.mTextures, TextureTable::sCapacity);

            SceneDesc unreserved(identities);
            const MeshIndex mesh = Testing::addQuadMesh(unreserved);
            unreserved.addInstance(MeshInstance{ .mMesh = mesh });
            const void* const first = unreserved.placements().getRows().items().data();
            unreserved.addInstance(MeshInstance{ .mMesh = mesh });
            EXPECT_NE(unreserved.placements().getRows().items().data(), first)
                << "a scene opened at nought reserved rows";
        }

        /// A morphed mesh holds its base as its bind pose and its weights as its pose, and the offsets of
        /// every target laid end to end beside it. Hand-counted: two targets over four vertices is eight
        /// offsets, the base's four zeroes first; a pose is two weights, the base's carried and never read.
        TEST(RtxSceneDescTest, aMorphedMeshHoldsItsTargetsAndNamesItselfOncePerPose)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            std::array<osg::Vec3f, 8> offsets{};
            for (std::size_t vertex = 4; vertex < 8; ++vertex)
                offsets[vertex] = osg::Vec3f(0.0f, 0.0f, 1.0f);

            const MeshArrays quad{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices };
            const MorphSpec targets{ .mOffsets = offsets, .mTargets = 2 };
            const DeformedMesh added = Testing::addMesh(scene, quad, {}, targets);
            const DeformerIndex morph = added.mDeformer;
            const MeshIndex face = added.mMesh;
            ASSERT_EQ(scene.deformers().getRows().size(), 1u);
            EXPECT_EQ(std::get<Morph>(scene.deformers().getRows()[morph].mBy).mTargets, 2u);
            EXPECT_EQ(vertexCountOf(scene.deformers().getRows()[morph]), 4u);
            EXPECT_EQ(scene.deformers().getMorphOffsets().size(), 8u);
            EXPECT_EQ(scene.deformers().getMorphOffsets()[6], osg::Vec3f(0.0f, 0.0f, 1.0f));
            EXPECT_EQ(sorted(scene.deformers().getArrived()), (std::vector{ morph }));

            EXPECT_EQ(scene.deformers().kindOf(scene.meshes().getRows()[face]), Deform::Morph);
            EXPECT_EQ(scene.deformers().getHolds(morph), 1u);
            EXPECT_EQ(scene.deformers().getPoses().size(), 1u) << "two weights fit one word";
            EXPECT_EQ(scene.deformers().getBindVertexCount(), 4u);

            const std::array smiling{ 1.0f, 0.5f };
            const osg::BoundingBoxf reach(osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 1.0f, 0.5f));
            Testing::poseMorph(scene, face, smiling, reach);
            Testing::poseMorph(scene, face, smiling, reach);
            EXPECT_EQ(sorted(scene.meshes().getDeformed()), (std::vector{ face }));
            EXPECT_EQ(weightAt(scene.getMeshPose(face), 1), 0.5f);
            EXPECT_EQ(scene.meshes().getRows()[face].mBounds, reach);

            scene.clearPlacement();
            Testing::poseMorph(scene, face, smiling, reach);
            EXPECT_TRUE(scene.meshes().getDeformed().empty()) << "an unchanged pose named a structure to refit";

            // The morph goes with its mesh and its offsets with it: the next set of the same shape
            // lands where they were.
            Testing::letGoMesh(scene, face);
            EXPECT_EQ(scene.deformers().getHolds(morph), 0u);
            EXPECT_EQ(vertexCountOf(scene.deformers().getRows()[morph]), 0u);
            EXPECT_EQ(Testing::addMesh(scene, quad, {}, targets).mDeformer, morph);
            EXPECT_EQ(scene.deformers().getMorphOffsets().size(), 8u);
        }

        /// **A pose is words, and a morph's last word is zero past its weights.** Five targets are two
        /// words: (5 + 3) / 4. The three floats past the fifth weight are what the compare reads and the
        /// digest hashes, so they are written and not left as the run's last tenant left them.
        TEST(RtxSceneDescTest, aMorphOfFiveTargetsTakesTwoWordsZeroPastTheLastWeight)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            const std::vector<osg::Vec3f> offsets(20, osg::Vec3f(0.0f, 0.0f, 1.0f));
            const DeformedMesh added = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices }, {},
                MorphSpec{ .mOffsets = offsets, .mTargets = 5 });
            const DeformerIndex morph = added.mDeformer;
            const MeshIndex face = added.mMesh;
            EXPECT_EQ(poseWordsOf(scene.deformers().getRows()[morph]), 2u);
            EXPECT_EQ(vertexCountOf(scene.deformers().getRows()[morph]), 4u);
            ASSERT_EQ(scene.deformers().getPoses().size(), 2u);

            const std::array weights{ 1.0f, 0.125f, 0.25f, 0.375f, 0.5f };
            const osg::BoundingBoxf reach(osg::Vec3f(), osg::Vec3f(1.0f, 1.0f, 1.0f));
            Testing::poseMorph(scene, face, weights, reach);

            const std::span<const PoseWord> pose = scene.getMeshPose(face);
            ASSERT_EQ(pose.size(), 2u);
            EXPECT_EQ(pose[0], (PoseWord{ { 1.0f, 0.125f, 0.25f, 0.375f } }));
            EXPECT_EQ(pose[1], (PoseWord{ { 0.5f, 0.0f, 0.0f, 0.0f } }));
            EXPECT_EQ(weightAt(pose, 4), 0.5f);

            // The same five again is nothing to refit, and a change in the fifth, in the second
            // word, is.
            scene.clearPlacement();
            Testing::poseMorph(scene, face, weights, reach);
            EXPECT_TRUE(scene.meshes().getDeformed().empty());

            const std::array lifted{ 1.0f, 0.125f, 0.25f, 0.375f, 0.75f };
            Testing::poseMorph(scene, face, lifted, reach);
            EXPECT_EQ(sorted(scene.meshes().getDeformed()), (std::vector{ face }));
            EXPECT_EQ(weightAt(scene.getMeshPose(face), 4), 0.75f);

            // And a bone is three words, laid row by row after the skin's transform's three, so
            // the same words read back as the transform and the bones.
            const std::array bones{ Testing::boneUp(5.0f), Testing::boneUp(7.0f) };
            const Shaders::GpuBone transform = Testing::boneUp(3.0f);
            std::vector<PoseWord> words;
            packRig(transform, bones, words);
            ASSERT_EQ(words.size(), 9u);
            EXPECT_EQ(words[2], (PoseWord{ { 0.0f, 0.0f, 1.0f, 3.0f } }));
            EXPECT_EQ(words[5], (PoseWord{ { 0.0f, 0.0f, 1.0f, 5.0f } }));
            EXPECT_EQ(skinTransformOf(words), transform);
            EXPECT_EQ(boneAt(words, 1), bones[1]);
        }

        /// The finding the caller made about a mesh is kept beside its range, for a backend that
        /// builds a deforming mesh's structure to be refitted, and a slot given back forgets what
        /// stood there.
        TEST(RtxSceneDescTest, aMeshCarriesWhetherItDeforms)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex still = Testing::addQuadMesh(scene);
            EXPECT_EQ(scene.deformers().kindOf(scene.meshes().getRows()[still]), Deform::None);

            const MeshIndex rig = Testing::addOneBoneBody(
                scene, MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices })
                                      .mMesh;
            EXPECT_EQ(scene.deformers().kindOf(scene.meshes().getRows()[rig]), Deform::Rig);

            const MeshIndex dressed = Testing::addQuadMesh(scene);

            Testing::letGoMesh(scene, dressed);
            EXPECT_EQ(scene.meshes().getRows()[dressed].mVertices.mCount, 0u);
        }

        /// The counts follow every write to a placement: placed, faded across opaque, reclassed
        /// through the material it wears, and dropped. Each step is hand-counted, and the flags a
        /// row keeps take back exactly what they added — the maps' among them.
        TEST(RtxSceneDescTest, theCountsFollowEachPlacementAsItIsStoodFadedReclassedAndDropped)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const TextureIndex leaf = scene.textures().add(VFS::Path::NormalizedView("textures/leaf.dds"));
            const TextureIndex ripples = scene.textures().add(
                VFS::Path::NormalizedView("textures/ripples_n.dds"), TextureWrap::Repeat, TextureEncoding::Normal);

            // A cutout: blended, all there, with a diffuse map to read a mask out of.
            const MaterialIndex foliage
                = scene.addMaterial(Material{ .mDiffuse = leaf, .mAlphaMode = AlphaMode::Blend });
            const MaterialIndex sea = scene.addMaterial(Material{ .mKind = MaterialKind::Water });

            const auto counts = [&] { return scene.placements().getCounts(); };
            EXPECT_EQ(counts().mPlaced, 0u);

            const PlacementIndex one = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = foliage });
            EXPECT_EQ(counts().mPlaced, 1u);
            EXPECT_EQ(counts().mCutout, 1u);
            EXPECT_EQ(counts().mWater, 0u);

            // The player's arms: the class is counted beside the cutout.
            scene.addInstance(
                MeshInstance{ .mMesh = mesh, .mMaterial = foliage, .mClass = InstanceClass::FirstPerson });
            EXPECT_EQ(counts().mPlaced, 2u);
            EXPECT_EQ(counts().mCutout, 2u);
            EXPECT_EQ(counts().mFirstPerson, 1u);

            // A cutout the game is fading is translucent and never asked the cutout's question.
            scene.placements().fade(one, 0.5f);
            EXPECT_EQ(counts().mCutout, 1u);
            scene.placements().fade(one, 1.0f);
            EXPECT_EQ(counts().mCutout, 2u);

            // The material turns to water under both, and the row's own facts follow it.
            scene.setMaterial(foliage, Material{ .mKind = MaterialKind::Water, .mDiffuse = leaf });
            EXPECT_EQ(counts().mCutout, 0u);
            EXPECT_EQ(counts().mWater, 2u);
            EXPECT_EQ(counts().mFirstPerson, 1u);
            EXPECT_EQ(scene.placements().getRows()[one].mWorn.mKind, MaterialKind::Water);

            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = sea });
            EXPECT_EQ(counts().mWater, 3u);
            EXPECT_EQ(counts().mPlaced, 3u);

            scene.dropInstance(one, Stander::Walk);
            EXPECT_EQ(counts().mPlaced, 2u);
            EXPECT_EQ(counts().mWater, 2u);
            EXPECT_EQ(counts().mFirstPerson, 1u);
            EXPECT_EQ(counts().mCutout, 0u);

            // A normal map and a specular map each count as mapped, and a reclass that takes both
            // away takes the count back: the sea's one placement, then the arms' as well.
            EXPECT_EQ(counts().mMapped, 0u);
            scene.setMaterial(sea, Material{ .mKind = MaterialKind::Water, .mNormal = ripples });
            EXPECT_EQ(counts().mMapped, 1u);
            scene.setMaterial(foliage, Material{ .mDiffuse = leaf, .mSpecular = leaf });
            EXPECT_EQ(counts().mMapped, 2u);
            scene.setMaterial(sea, Material{ .mKind = MaterialKind::Water });
            EXPECT_EQ(counts().mMapped, 1u);

            scene.setMaterial(foliage, Material{ .mDiffuse = leaf });
            EXPECT_EQ(counts().mMapped, 0u);

            // A detail, a decal, a bump or a gloss map counts apart from the maps too, each on its own, and a normal
            // map beside one counts in both.
            EXPECT_EQ(counts().mModMapped, 0u);
            for (const Material& worn :
                { Material{ .mDiffuse = leaf, .mDetail = leaf }, Material{ .mDiffuse = leaf, .mDecal = leaf },
                    Material{ .mDiffuse = leaf, .mBump = leaf }, Material{ .mDiffuse = leaf, .mGloss = leaf } })
            {
                scene.setMaterial(foliage, worn);
                EXPECT_EQ(counts().mModMapped, 1u);
                EXPECT_EQ(counts().mMapped, 0u);
            }
            // The ripples' slot went back when the sea let go of them, so they are asked for again.
            const TextureIndex normal = scene.textures().add(
                VFS::Path::NormalizedView("textures/ripples_n.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
            scene.setMaterial(foliage, Material{ .mDiffuse = leaf, .mNormal = normal, .mDetail = leaf });
            EXPECT_EQ(counts().mModMapped, 1u);
            EXPECT_EQ(counts().mMapped, 1u);
            scene.setMaterial(foliage, Material{ .mDiffuse = leaf });
            EXPECT_EQ(counts().mModMapped, 0u);
        }

        /// A reclass reaches the placements wearing the material and no other, and a mesh's list the
        /// placements placing it and no other, through the lists threaded through the slots: a dropped
        /// slot or one taken over under another material and mesh is left out of the old lists.
        TEST(RtxSceneDescTest, aReclassOrAMeshReachesOnlyItsOwnPlacements)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            // Three meshes of their own, at three heights: one geometry is one mesh (`SceneDesc::addMesh`).
            const std::array<osg::Vec3f, 4> raised{ osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(1.0f, 0.0f, 1.0f),
                osg::Vec3f(1.0f, 1.0f, 1.0f), osg::Vec3f(0.0f, 1.0f, 1.0f) };
            const std::array<osg::Vec3f, 4> higher{ osg::Vec3f(0.0f, 0.0f, 2.0f), osg::Vec3f(1.0f, 0.0f, 2.0f),
                osg::Vec3f(1.0f, 1.0f, 2.0f), osg::Vec3f(0.0f, 1.0f, 2.0f) };
            const MeshIndex other = Testing::addQuadMesh(scene, raised);
            const MeshIndex unplaced = Testing::addQuadMesh(scene, higher);
            const MaterialIndex glass = scene.addMaterial(Material{ .mOpacity = 0.5f, .mAlphaMode = AlphaMode::Blend });
            const MaterialIndex stone = scene.addMaterial(Material{ .mAlphaMode = AlphaMode::Blend });

            const PlacementIndex one = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = glass });
            const PlacementIndex two = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = glass });
            const PlacementIndex three = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = stone });
            const PlacementIndex bare = scene.addInstance(MeshInstance{ .mMesh = other });
            scene.placements().advance();

            const auto reclass = [&](const MaterialIndex material, const float opacity) {
                Material worn = scene.materials().getRows()[material];
                worn.mOpacity = opacity;
                scene.setMaterial(material, worn);
            };
            const auto placing = [&](const MeshIndex placed) {
                std::vector<PlacementIndex> slots;
                scene.placements().forEachPlacing(placed, [&](const PlacementIndex slot) { slots.push_back(slot); });
                return sorted(std::span<const PlacementIndex>(slots));
            };

            EXPECT_EQ(placing(mesh), (std::vector{ one, two, three }));
            EXPECT_EQ(placing(other), (std::vector{ bare }));
            EXPECT_TRUE(placing(unplaced).empty()) << "a mesh nothing places, past every list made";

            reclass(glass, 1.0f);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ one, two }));
            scene.placements().advance();

            // A dropped slot leaves the list, and the placement that takes the slot over under
            // another material joins that one's.
            scene.dropInstance(two, Stander::Walk);
            scene.placements().advance();
            EXPECT_EQ(placing(mesh), (std::vector{ one, three }));
            EXPECT_EQ(scene.addInstance(MeshInstance{ .mMesh = other, .mMaterial = stone }), two);
            scene.placements().advance();
            EXPECT_EQ(placing(mesh), (std::vector{ one, three }));
            EXPECT_EQ(placing(other), (std::vector{ two, bare }));

            reclass(glass, 0.5f);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ one }));
            scene.placements().advance();

            reclass(stone, 0.5f);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ two, three }));
            scene.placements().advance();

            // And a placement wearing nothing is on no list, so it is never reported for one.
            scene.dropInstance(bare, Stander::Walk);
            scene.placements().advance();
            reclass(glass, 1.0f);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ one }));
            EXPECT_EQ(placing(other), (std::vector{ two })) << "the oldest dropped, the newest kept";

            // `three` is the newest on the first mesh's list, and a list keeps its tail when its
            // head goes, as it kept its ends when `two` went from the middle.
            scene.dropInstance(three, Stander::Walk);
            EXPECT_EQ(placing(mesh), (std::vector{ one }));
        }

        /// Every change to a placement's row is reported, and nothing else is.
        ///
        /// **What lets a backend rewrite hundreds of rows a frame and not tens of thousands.** Transform,
        /// opacity and what traversal is told about the material each make a row; a texture scrolling
        /// under the same material does not. What settled is reported the frame after, or a backend would
        /// leave last frame's motion in a row for ever; a row written with no motion settles nothing.
        TEST(RtxSceneDescTest, aRowIsReportedWhenAPlacementIsPlacedMovedFadedDroppedOrReclassed)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const MaterialIndex glass = scene.addMaterial(Material{
                .mOpacity = 0.5f,
                .mAlphaMode = AlphaMode::Blend,
            });

            const PlacementIndex one = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = glass });
            const PlacementIndex two = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = glass });
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ one, two })) << "a placement made is a row";
            EXPECT_TRUE(scene.placements().getSettled().empty());

            scene.placements().advance();
            EXPECT_TRUE(scene.placements().getMoved().empty());
            EXPECT_TRUE(scene.placements().getSettled().empty()) << "a placement made where it stands has no motion";

            // A fade that changes the number is a row; one that does not is nothing. And the settled
            // list is the last moved list and nothing older.
            scene.placements().fade(one, 0.5f);
            scene.placements().fade(one, 0.5f);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ one }));
            scene.placements().advance();
            EXPECT_TRUE(scene.placements().getSettled().empty()) << "a fade on the spot has no motion";

            // A material crossing opaque re-classes every placement wearing it; a texture scrolling
            // under it re-classes none.
            Material worn = scene.materials().getRows()[glass];
            worn.mUnitTransforms[0] = osg::Vec4f(1.0f, 1.0f, 0.25f, 0.0f);
            scene.setMaterial(glass, worn);
            EXPECT_TRUE(scene.placements().getMoved().empty())
                << "a texture scrolling reported the placements wearing it";

            worn.mOpacity = 1.0f;
            scene.setMaterial(glass, worn);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ one, two }));
            scene.placements().advance();

            // A move and a fade in the same frame are one row, named once: it is written whole, so a
            // second name would write it again for nothing.
            const WorldTransform stood = scene.placements().getRows()[two].mInstance.mTransform;
            scene.placements().move(two, WorldTransform(osg::Matrixf::translate(0.0f, 0.0f, 5.0f)), Stander::Walk);
            scene.placements().fade(two, 0.25f);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ two }));
            EXPECT_EQ(scene.placements().getRows()[two].mPrevious, stood) << "a move forgot where it was";
            scene.placements().advance();
            EXPECT_EQ(sorted(scene.placements().getSettled()), (std::vector{ two }));

            // **A jump is a row to write with no motion**: where the slot stood is where it stands,
            // so a history at its new pixels is refused. A jump to where it stands is nothing.
            const WorldTransform landed(osg::Matrixf::translate(4000.0f, 0.0f, 5.0f));
            EXPECT_TRUE(scene.placements().jump(two, landed));
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ two }));
            EXPECT_EQ(scene.placements().getRows()[two].mInstance.mTransform, landed);
            EXPECT_EQ(scene.placements().getRows()[two].mPrevious, landed) << "a jump carried its step as motion";
            scene.placements().advance();
            EXPECT_FALSE(scene.placements().jump(two, landed));
            EXPECT_TRUE(scene.placements().getMoved().empty());
            scene.placements().advance();

            // **And a jump to where a walk moved it, with no hand-over between, is motionless too**: the walk's
            // step is no motion once the slot is said to have jumped there.
            const WorldTransform further(osg::Matrixf::translate(4100.0f, 0.0f, 5.0f));
            EXPECT_TRUE(scene.placements().move(two, further, Stander::Walk));
            EXPECT_FALSE(scene.placements().jump(two, further)) << "it already stands there";
            EXPECT_EQ(scene.placements().getRows()[two].mPrevious, further) << "the walk's step carried as motion";
            scene.placements().advance();
            EXPECT_TRUE(scene.placements().getSettled().empty());

            // A dropped slot is a row to write inactive, and the slot it frees is the next
            // placement's — both reported, on the frames they happen.
            scene.dropInstance(two, Stander::Walk);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ two }));
            scene.placements().advance();
            EXPECT_EQ(scene.addInstance(MeshInstance{ .mMesh = mesh }), two);
            EXPECT_EQ(sorted(scene.placements().getMoved()), (std::vector{ two }));

            // **An advance moves what was written into what settled, and leaves nothing behind
            // it.** A row still named as moved on the frame after it was written is a row a backend
            // writes twice, for ever.
            scene.placements().advance();
            EXPECT_TRUE(scene.placements().getMoved().empty());
            EXPECT_TRUE(scene.placements().getSettled().empty()) << "a slot taken over where it stands has no motion";

            // **A scene taken about another origin names no row to write**: a row is laid about a corner of
            // its own (`InstanceRecord::mAbout`). Ten tiles along x.
            const SceneOrigin away = SceneOrigin::nearest(Misc::WorldPosition(81920.0, 0.0, 0.0));
            scene.setOrigin(away);
            EXPECT_EQ(scene.getOrigin(), away);
            EXPECT_TRUE(scene.placements().getMoved().empty()) << "a row written again for the frame's origin";
        }

        TEST(RtxSceneDescTest, anEmitterCarriesItsSpritesAndTheSphereThatHoldsThem)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const TextureIndex texture = scene.textures().add(VFS::Path::NormalizedView("textures/tx_fire_00.dds"));

            // The bake of the texture's alpha sits in the same table, which is why the count of
            // textures at the end is two.
            const TextureIndex lighting = scene.textures().addSpriteLight(texture);

            const std::array sPlume{
                Sprite{ .mPosition = osg::Vec3f(0.0f, 0.0f, 0.0f),
                    .mRadius = 1.0f,
                    .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                    .mAlpha = 1.0f },
                Sprite{ .mPosition = osg::Vec3f(0.0f, 0.0f, 0.0f),
                    .mRadius = 1.0f,
                    .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                    .mAlpha = 1.0f },
                Sprite{ .mPosition = osg::Vec3f(4.0f, 0.0f, 0.0f),
                    .mRadius = 1.0f,
                    .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                    .mAlpha = 1.0f },
            };
            const std::array sSmoke{ Sprite{ .mPosition = osg::Vec3f(0.0f, 0.0f, 10.0f),
                .mRadius = 2.0f,
                .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                .mAlpha = 1.0f } };

            scene.addEmitter(
                sPlume, EmitterSpec{ .mTexture = texture, .mBlend = BlendKind::Add, .mLighting = lighting });
            ASSERT_EQ(scene.emitters().size(), 1u);

            // An emitter with nothing alive in it is not an emitter, and the next one that has
            // something starts where the first left off rather than where a placeholder would have.
            scene.addEmitter({}, EmitterSpec{ .mTexture = texture, .mBlend = BlendKind::Over });
            EXPECT_EQ(scene.emitters().size(), 1u);

            scene.addEmitter(sSmoke, EmitterSpec{ .mTexture = texture, .mBlend = BlendKind::Over });
            ASSERT_EQ(scene.emitters().size(), 2u);

            // Named once the adds are done, for the reason `SceneDesc`'s spans give.
            const std::span<const SpriteEmitter> made = scene.emitters();

            EXPECT_EQ(made[0].mCentre, osg::Vec3f(2.0f, 0.0f, 0.0f));
            EXPECT_FLOAT_EQ(made[0].mReach, 3.0f);
            EXPECT_EQ(spritesOf(made[0]), (Rtx::Run{ .mOffset = 0, .mCount = 3 }));
            EXPECT_EQ(made[0].mTexture, texture.at());
            EXPECT_EQ(made[0].mLighting, lighting.at());
            EXPECT_TRUE(made[0].isAdditive());

            EXPECT_EQ(spritesOf(made[1]), (Rtx::Run{ .mOffset = 3, .mCount = 1 }));
            EXPECT_FALSE(made[1].isAdditive()) << "the blend the file asked for is what tells the two apart";
            EXPECT_EQ(made[1].mLighting, Shaders::NO_TEXTURE) << "an emitter with no bake is lit as a card";
            EXPECT_EQ(scene.sprites().size(), 4u);
            EXPECT_EQ(scene.sprites()[3].mPosition, osg::Vec3f(0.0f, 0.0f, 10.0f));

            // Each sprite names the emitter that placed it, which the scene alone knows.
            EXPECT_EQ(scene.sprites()[0].mEmitter, 0u);
            EXPECT_EQ(scene.sprites()[2].mEmitter, 0u);
            EXPECT_EQ(scene.sprites()[3].mEmitter, 1u);

            // A frame's worth, so they go when the frame's placements do — and the texture they name
            // stays, because the array it indexes was uploaded when the scene was built.
            scene.clearPlacement();
            EXPECT_TRUE(scene.emitters().empty());
            EXPECT_TRUE(scene.sprites().empty());
            EXPECT_EQ(scene.textures().getRows().size(), 2u);
        }

        /// A quad that hangs in the world reaches further than its own width, and its sphere knows.
        ///
        /// **Morrowind's rain is why `osgParticle` has a `FIXED` mode at all.** A billboard is a disc of
        /// one radius; a fixed quad's *lengths* are the shape — rain's X is squashed to a tenth against a
        /// Y pointing straight down — so the reach is measured on the axis, which a bounding sphere
        /// cannot guess: a streak ten times as tall as wide, measured on the width, is cut off at a tenth.
        TEST(RtxSceneDescTest, aFixedSpriteReachesByItsOwnAxesAndAnEyeFacingOneByItsRadius)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const TextureIndex texture = scene.textures().add(VFS::Path::NormalizedView("textures/tx_raindrop_01.dds"));

            // Facing the eye: a disc, and the reach is the radius.
            const std::array disc{ Sprite{ .mPosition = osg::Vec3f(),
                .mRadius = 10.0f,
                .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                .mAlpha = 1.0f } };

            // Morrowind's own rain shape. The quad runs `+-0.1 * 10` across and `+-1 * 10` down, so
            // its corner is `|(0.1, 0, -1)| * 10 = 10.0499` from the middle — and that, not the ten,
            // is what has to fit in the sphere.
            const std::array streak{ Sprite{ .mPosition = osg::Vec3f(),
                .mRadius = 10.0f,
                .mAxis = osg::Vec3f(0.0f, 0.0f, -1.0f),
                .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                .mAlpha = 1.0f } };

            // The same streak leant by the wind, which is what the last claim below is measured on.
            const std::array leant{ Sprite{ .mPosition = osg::Vec3f(),
                .mRadius = 10.0f,
                .mAxis = osg::Vec3f(0.0f, 0.5f, -0.8660254f),
                .mColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                .mAlpha = 1.0f } };

            // **Every add before any read**, for the reason `SceneDesc`'s spans give: a row named
            // while another emitter is still to come is a row the next `addEmitter` moves out from
            // under the name.
            scene.addEmitter(disc, EmitterSpec{ .mTexture = texture, .mBlend = BlendKind::Over });
            scene.addEmitter(streak, EmitterSpec{ .mTexture = texture, .mBlend = BlendKind::Over, .mWidth = 0.1f });
            scene.addEmitter(leant, EmitterSpec{ .mTexture = texture, .mBlend = BlendKind::Over, .mWidth = 0.1f });

            ASSERT_EQ(scene.emitters().size(), 3u);
            const std::span<const SpriteEmitter> made = scene.emitters();

            EXPECT_FLOAT_EQ(made[0].mWidth, 0.0f) << "a width of nothing is a billboard";
            EXPECT_FLOAT_EQ(made[0].mReach, 10.0f);

            EXPECT_FLOAT_EQ(made[1].mWidth, 0.1f) << "carried as authored, because the length is the shape";
            EXPECT_NEAR(made[1].mReach, 10.0499f, 1e-3f);
            EXPECT_GT(made[1].mReach, 10.0f) << "further than the radius alone would have reached";

            // **And the axis is what the reach is measured on**, not the width beside it: a streak
            // leant by the wind reaches exactly as far as one falling straight down.
            EXPECT_NEAR(made[2].mReach, made[1].mReach, 1e-3f);
        }

        /// The unit quad lifted to `z`, so a mesh can be told apart by what came back out of it.
        std::array<osg::Vec3f, 4> quadAt(float z)
        {
            std::array<osg::Vec3f, 4> lifted = Testing::sUnitQuad;
            for (osg::Vec3f& vertex : lifted)
                vertex.z() = z;

            return lifted;
        }

        /// The unit triangle lifted the same way, so that a mesh beside the quads has a length of
        /// its own to be packed against.
        std::array<osg::Vec3f, 3> triangleAt(float z)
        {
            std::array<osg::Vec3f, 3> lifted = Testing::sUnitTriangle;
            for (osg::Vec3f& vertex : lifted)
                vertex.z() = z;

            return lifted;
        }

        /// A freed mesh keeps its index, and the room it held goes back for the next mesh to take.
        ///
        /// Hand-counted: meshes of 4, 3 and 4 vertices sit at vertex offsets 0, 4 and 7 and index offsets
        /// 0, 6 and 9. Freeing the middle moves nothing, and the hole is exactly a triangle. **Not
        /// compacting is the point**: a mesh index names every bottom-level structure in the world.
        TEST(RtxSceneDescTest, aFreedMeshKeepsItsSlotAndTheNextThatFitsTakesIt)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const std::array quads{ quadAt(0.0f), quadAt(2.0f) };
            const MeshIndex first = Testing::addQuadMesh(scene, quads[0]);
            const MeshIndex middle = Testing::addMesh(
                scene, MeshArrays{ .mPositions = triangleAt(5.0f), .mIndices = Testing::sTriangleIndices });
            const MeshIndex last = Testing::addQuadMesh(scene, quads[1]);

            ASSERT_EQ(scene.meshes().getVertexRuns().getEnd(), 11u);
            ASSERT_EQ(scene.meshes().getIndexRuns().getEnd(), 15u);
            ASSERT_EQ(scene.meshes().getRows()[last].mVertices.mOffset, 7u);

            const StructureRevision was = scene.getStructureRevision();
            Testing::letGoMesh(scene, middle);

            // Nothing moved, nothing shrank, and every index still means what it meant.
            EXPECT_EQ(scene.meshes().getRows().size(), 3u);
            EXPECT_EQ(scene.meshes().getVertexRuns().getEnd(), 11u);
            EXPECT_EQ(scene.meshes().getIndexRuns().getEnd(), 15u);
            EXPECT_EQ(scene.meshes().getRows()[last].mVertices.mOffset, 7u);
            EXPECT_EQ(scene.meshes().getArrival(first).mPositions[0].z(), 0.0f);
            EXPECT_EQ(scene.meshes().getArrival(last).mPositions[0].z(), 2.0f);

            // The freed one describes nothing until something takes it, so a backend that walks the
            // table builds a structure over no triangles rather than over somebody else's.
            EXPECT_EQ(scene.meshes().getRows()[middle].mVertices.mCount, 0u);
            EXPECT_EQ(scene.meshes().getRows()[middle].mIndices.mCount, 0u);

            EXPECT_EQ(scene.getStructureRevision(), was)
                << "nothing arrived, so nothing built from these indices is out of date";

            // **The drop names the slot it gave up, and it stops being an arrival by naming it.**
            // Nothing has been handed over, so all three are still spoken for — two as arrivals and
            // the third as a departure, never as both.
            scene.compact();
            EXPECT_EQ(sorted(scene.meshes().getFreed()), (std::vector{ middle }));
            EXPECT_EQ(sorted(scene.meshes().getArrived()), (std::vector{ first, last }));

            // A triangle fits the hole exactly and takes it back, at the index and the offset the
            // old one had.
            const MeshIndex moved = Testing::addMesh(
                scene, MeshArrays{ .mPositions = triangleAt(5.0f), .mIndices = Testing::sTriangleIndices });
            EXPECT_EQ(moved, middle);
            EXPECT_EQ(scene.meshes().getRows()[moved].mVertices.mOffset, 4u);
            EXPECT_EQ(scene.meshes().getRows()[moved].mVertices.mCount, 3u);
            EXPECT_EQ(scene.meshes().getVertexRuns().getEnd(), 11u) << "a reused slot appended";
            EXPECT_GT(scene.getStructureRevision().mMeshes, was.mMeshes)
                << "a slot taken over holds different geometry";

            // And the last mesh is still where it was, which a compaction is what would break.
            EXPECT_EQ(scene.meshes().getArrival(last).mPositions[0].z(), 2.0f);

            // **Taking the slot back moves it the other way**, which is what lets a backend apply
            // the two lists in either order: this slot is built and not then destroyed, whichever
            // half it does first.
            scene.compact();
            EXPECT_EQ(sorted(scene.meshes().getArrived()), (std::vector{ first, moved, last }));
            EXPECT_TRUE(scene.meshes().getFreed().empty()) << "a slot taken back was still reported as gone";

            scene.clearArrivals();
            EXPECT_TRUE(scene.meshes().getArrived().empty());
            EXPECT_TRUE(scene.meshes().getFreed().empty());
        }

        /// A mesh arriving is told from a texture arriving, and a reused slot counts as an arrival.
        ///
        /// **The guard a backend builds on, and getting it wrong crashes.** `VulkanRenderer` rebuilds its
        /// acceleration structures when a mesh arrives, not a texture; the table's *size* cannot see a
        /// freed slot taken over, and a skinned body landing in one would be refitted into a structure
        /// never made for it, a build into a null handle.
        TEST(RtxSceneDescTest, aMeshArrivingIsToldFromATextureArrivingAndAReusedSlotIsAnArrival)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex slot = Testing::addQuadMesh(scene);

            const std::uint64_t meshes = scene.meshes().getRevision();
            const StructureRevision structure = scene.getStructureRevision();

            // A texture is an upload, not a structure to build.
            scene.textures().add(VFS::Path::NormalizedView("textures/tx_stone.dds"));
            EXPECT_EQ(scene.meshes().getRevision(), meshes) << "a texture asked for the structures to be built again";
            EXPECT_GT(scene.getStructureRevision().mTextures, structure.mTextures);

            // The slot comes back and is taken over. The table is the same size it was, and what is
            // in it is not.
            Testing::letGoMesh(scene, slot);
            EXPECT_EQ(scene.meshes().getRevision(), meshes)
                << "a cell leaving asked for the structures to be built again";

            EXPECT_EQ(Testing::addMesh(
                          scene, MeshArrays{ .mPositions = triangleAt(5.0f), .mIndices = Testing::sTriangleIndices }),
                slot);
            EXPECT_EQ(scene.meshes().getRows().size(), 1u)
                << "the table grew, so a size test would have caught this anyway";
            EXPECT_GT(scene.meshes().getRevision(), meshes) << "a slot taken over went unnoticed";

            // **The last word wins.** Freed and then taken over inside one frame, the slot is an
            // arrival and not a departure; arrived and then freed inside one frame, it is a
            // departure the backend is told of a slot it never built — `BottomLevelStore::release`
            // takes that as nothing, and the hand-over relies on it.
            scene.compact();
            EXPECT_EQ(sorted(scene.meshes().getArrived()), (std::vector{ slot }));
            EXPECT_TRUE(scene.meshes().getFreed().empty()) << "a slot taken over was still reported gone";

            scene.clearArrivals();
            const MeshIndex brief = Testing::addQuadMesh(scene);
            Testing::letGoMesh(scene, brief);
            scene.compact();
            EXPECT_TRUE(scene.meshes().getArrived().empty())
                << "a slot that went inside the frame was still an arrival";
            EXPECT_EQ(sorted(scene.meshes().getFreed()), (std::vector{ brief }));
        }

        /// Room given back is reused, and a mesh with nowhere to fit appends rather than being refused.
        ///
        /// **Two freed neighbours are one hole and not two**: a twelve-vertex and a four-vertex mesh both
        /// go and leave a single run of twelve rather than a pair that holds nothing bigger than the
        /// larger — which is why the geometry buffers stop growing once a player has travelled a while.
        /// Hand-counted: 8, 4 and 4 vertices at 0, 8 and 12, and 12, 6 and 6 indices at 0, 12 and 18.
        TEST(RtxSceneDescTest, roomGivenBackIsMergedAndReused)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            // Eight vertices and twelve indices, which is two quads' worth in one mesh; each somewhere of its own, as
            // every mesh here is, since a static mesh is the one its content is (`SceneDesc::addMesh`).
            std::vector<std::vector<osg::Vec3f>> bigs;
            std::vector<std::uint32_t> bigIndices;
            const auto big = [&](const float at) {
                std::vector<osg::Vec3f>& positions = bigs.emplace_back();
                bigIndices.clear();
                for (std::int32_t copy = 0; copy < 2; ++copy)
                {
                    for (const osg::Vec3f& vertex : quadAt(at + static_cast<float>(copy)))
                        positions.push_back(vertex);
                    for (const std::uint32_t index : Testing::sQuadIndices)
                        bigIndices.push_back(index + static_cast<std::uint32_t>(copy) * 4u);
                }
                return Testing::addMesh(scene, MeshArrays{ .mPositions = positions, .mIndices = bigIndices });
            };
            const auto quad = [&](const float at) {
                const std::array<osg::Vec3f, 4> corners = quadAt(at);
                return Testing::addQuadMesh(scene, corners);
            };

            const MeshIndex roomy = big(0.0f);
            const MeshIndex snug = quad(10.0f);
            const MeshIndex kept = quad(11.0f);

            ASSERT_EQ(scene.meshes().getRows()[roomy].mVertices.mOffset, 0u);
            ASSERT_EQ(scene.meshes().getRows()[snug].mVertices.mOffset, 8u);
            ASSERT_EQ(scene.meshes().getRows()[kept].mVertices.mOffset, 12u);

            Testing::letGoMesh(scene, roomy);
            Testing::letGoMesh(scene, snug);

            // Exactly the two that went, once each. Sorted, because the order the holders let go in
            // is not something a backend should have to know.
            EXPECT_EQ(sorted(scene.meshes().getFreed()), (std::vector{ roomy, snug }));

            const std::size_t vertices = scene.meshes().getVertexRuns().getEnd();
            ASSERT_EQ(vertices, 16u);

            // The quad takes the front of the merged hole and leaves eight vertices behind it.
            const MeshIndex front = quad(12.0f);
            EXPECT_EQ(scene.meshes().getRows()[front].mVertices.mOffset, 0u);

            // **Which is what the eight-vertex mesh then fits into.** Unmerged, the two holes were
            // eight and four and the four had just been spent, so this would have appended.
            const MeshIndex again = big(20.0f);
            EXPECT_EQ(scene.meshes().getRows()[again].mVertices.mOffset, 4u);
            EXPECT_EQ(scene.meshes().getVertexRuns().getEnd(), vertices) << "a mesh that fitted a hole appended anyway";

            // Both freed slots have been taken, the lower one first — `Rtx::SlotRows` says why a
            // table answers with the lowest and never with the last one given back.
            EXPECT_EQ(front, roomy);
            EXPECT_EQ(again, snug);

            // Nothing fits now, so this one goes on the end.
            EXPECT_EQ(big(30.0f), MeshIndex(3));
            EXPECT_GT(scene.meshes().getVertexRuns().getEnd(), vertices);
        }

        /// A slot taken over holds its own attributes and none of its predecessor's.
        ///
        /// **The one way a reused slot can be quietly wrong.** A reused slot holds the last tenant's
        /// normals unless cleared, and a surface lit by them looks lit rather than broken. What stands
        /// for nothing differs per buffer: a zero normal is "the triangle's plane", a white colour "no
        /// tint" (a hit multiplies by it), a zero tangent word no tangent.
        TEST(RtxSceneDescTest, aReusedSlotDoesNotInheritTheAttributesOfWhatStoodInIt)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshTable& meshes = scene.meshes();

            const std::array<osg::Vec3f, 4> normals{ osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f),
                osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f) };
            const std::array<osg::Vec2f, 4> uvs{ osg::Vec2f(0.5f, 0.5f), osg::Vec2f(0.5f, 0.5f), osg::Vec2f(0.5f, 0.5f),
                osg::Vec2f(0.5f, 0.5f) };
            const std::array<osg::Vec3f, 4> colours{ osg::Vec3f(0.25f, 0.0f, 0.0f), osg::Vec3f(0.25f, 0.0f, 0.0f),
                osg::Vec3f(0.25f, 0.0f, 0.0f), osg::Vec3f(0.25f, 0.0f, 0.0f) };
            const std::array<osg::Vec4f, 4> tangents{ osg::Vec4f(0.0f, 1.0f, 0.0f, 1.0f),
                osg::Vec4f(0.0f, 1.0f, 0.0f, 1.0f), osg::Vec4f(0.0f, 1.0f, 0.0f, 1.0f),
                osg::Vec4f(0.0f, 1.0f, 0.0f, 1.0f) };

            const MeshIndex slot = Testing::addMesh(scene,
                MeshArrays{ .mPositions = Testing::sUnitQuad,
                    .mNormals = normals,
                    .mTexCoords = uvs,
                    .mColours = colours,
                    .mTangents = tangents,
                    .mIndices = Testing::sQuadIndices });
            // Along x is the square's `(1, 0)`, steps `0x7FFE` and `0x3FFF`; a colour of a quarter is
            // the half `0x3400` in the low half of the first word, and the other halves nought.
            const MeshGeometry first = meshes.getArrival(slot);
            ASSERT_EQ(first.mNormals[0], 0x9FFFFFFEu);
            ASSERT_EQ(first.mColours[0].mRedGreen, 0x00003400u);
            ASSERT_EQ(first.mColours[0].mBlue, 0u);

            // Packed as they are written: along y is the square's `(0, 1)`, steps `0x3FFF` and
            // `0x7FFE`, the second fifteen bits up, and the present bit over them.
            ASSERT_EQ(first.mTangents[0], 0xBFFF3FFFu);
            ASSERT_TRUE(meshes.getRows()[slot].mTangents);

            // Handed over, so the arrivals' buffers are filled again where the last tenant stood, as the device's run
            // is.
            scene.clearArrivals();
            Testing::letGoMesh(scene, slot);
            EXPECT_EQ(Testing::addQuadMesh(scene), slot);

            const MeshGeometry second = meshes.getArrival(slot);
            EXPECT_EQ(second.mNormals[0], 0u) << "the slot kept the last tenant's normals";
            EXPECT_EQ(second.mTexCoords[0], osg::Vec2f());
            EXPECT_EQ(second.mColours[0].mRedGreen, 0x3C003C00u)
                << "the slot kept the last tenant's tint: white is the half `0x3C00` thrice";
            EXPECT_EQ(second.mColours[0].mBlue, 0x3C00u);
            EXPECT_EQ(second.mTangents[0], 0u) << "the slot kept the last tenant's tangents";
            EXPECT_FALSE(meshes.getRows()[slot].mTangents) << "the slot kept the last tenant's claim to tangents";
        }

        /// Three materials over four textures, with the first released — the state both tests below are
        /// each about one part of.
        ///
        /// **A struct rather than a fixture**, because `RtxSceneDescTest` is a suite of plain tests.
        struct ReleasedTerrain
        {
            static constexpr std::array sGroundWeights{ 0.25f, 0.25f, 0.25f, 0.25f };
            static constexpr std::array sSandWeights{ 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };

            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities };

            TextureIndex mGround = mScene.textures().add(VFS::Path::NormalizedView("textures/tx_ground.dds"));
            TextureIndex mStone = mScene.textures().add(VFS::Path::NormalizedView("textures/tx_stone.dds"));
            TextureIndex mSand = mScene.textures().add(VFS::Path::NormalizedView("textures/tx_sand.dds"));
            TextureIndex mMoss = mScene.textures().add(VFS::Path::NormalizedView("textures/tx_moss.dds"));

            MaterialIndex mDropped = sNoRow;
            MaterialIndex mPlain = sNoRow;
            MaterialIndex mKept = sNoRow;

            /// True where the scene arrived at the state the tests describe, which a caller asserts
            /// on rather than trusting.
            bool mReleased = false;

            /// What the two tables held before the release, which is what "they never shrink" is
            /// measured against.
            std::size_t mLayersBefore = 0;
            std::size_t mMasksBefore = 0;

            ReleasedTerrain()
            {
                const std::array droppedLayers{ Testing::layerOf(
                    mGround, mScene.materials().addMask(sGroundWeights), 2, 2) };
                const Rtx::Run droppedRun = mScene.materials().addLayers(droppedLayers);
                mDropped = mScene.addMaterial(Material{ .mKind = MaterialKind::Terrain, .mLayers = droppedRun });

                mPlain = mScene.addMaterial(Material{ .mDiffuse = mStone });

                const std::array keptLayers{ Testing::layerOf(mSand, mScene.materials().addMask(sSandWeights), 3, 3),
                    Testing::layerOf(mMoss) };
                const Rtx::Run keptRun = mScene.materials().addLayers(keptLayers);
                mKept = mScene.addMaterial(Material{ .mKind = MaterialKind::Terrain, .mLayers = keptRun });

                mLayersBefore = mScene.materials().getLayers().size();
                mMasksBefore = mScene.materials().getMaskRuns().getEnd();

                Testing::letGoMaterial(mScene, mDropped);
                mReleased = !mScene.materials().isLive(mDropped);
            }
        };

        /// A material frees its slot, and the layer run and masks behind it come back too.
        ///
        /// Hand-counted: layers at 0, 1 and 2, masks at 0 and 4 (nine weights behind four). Freeing the
        /// first leaves a one-long hole in the layers and a four-long one in the masks, and the next
        /// chunk of the same shape lands in both: travelling rather than accumulating a blend map per chunk.
        TEST(RtxSceneDescTest, releasingAMaterialGivesBackItsLayersAndMasks)
        {
            ReleasedTerrain terrain;
            SceneDesc& scene = terrain.mScene;
            ASSERT_TRUE(terrain.mReleased);
            ASSERT_EQ(terrain.mMoss, TextureIndex(3));
            ASSERT_EQ(terrain.mLayersBefore, 3u);
            ASSERT_EQ(terrain.mMasksBefore, 13u);

            // Every survivor is at the index it was given, which is what nothing moving means.
            EXPECT_EQ(scene.materials().getRows().size(), 3u);
            EXPECT_EQ(scene.materials().getRows()[terrain.mPlain].mDiffuse, terrain.mStone);
            EXPECT_EQ(scene.materials().getRows()[terrain.mKept].mLayers, (Rtx::Run{ .mOffset = 1, .mCount = 2 }));

            EXPECT_EQ(scene.materials().getLayers().size(), terrain.mLayersBefore)
                << "the tables never shrink, they are reused in place";
            EXPECT_EQ(scene.materials().getMaskRuns().getEnd(), terrain.mMasksBefore);
            EXPECT_EQ(scene.materials().getLayers()[1].mDiffuse, terrain.mSand.at());
            EXPECT_EQ(scene.materials().getLayers()[2].mDiffuse, terrain.mMoss.at());

            // **The next chunk of the same shape lands in the hole the first one left.** One layer
            // and four weights, which is exactly what went: both come back at zero and neither table
            // is any longer than it was.
            const std::array arrivingLayers{ Testing::layerOf(
                terrain.mMoss, scene.materials().addMask(ReleasedTerrain::sGroundWeights), 2, 2) };
            const Rtx::Run arrivingRun = scene.materials().addLayers(arrivingLayers);

            EXPECT_EQ(maskOf(arrivingLayers[0]), (Rtx::Run{ .mOffset = 0, .mCount = 4 })) << "the freed mask run";
            EXPECT_EQ(arrivingRun, (Rtx::Run{ .mOffset = 0, .mCount = 1 })) << "the freed layer run";
            EXPECT_EQ(scene.materials().getLayers().size(), terrain.mLayersBefore)
                << "the layer table grew past a hole that fitted";
            EXPECT_EQ(scene.materials().getMaskRuns().getEnd(), terrain.mMasksBefore)
                << "the mask table grew past a hole that fitted";

            // The freed slot goes to the next material asked for, whatever size it is: a material is
            // one size, so there is no fit to find.
            EXPECT_EQ(scene.addMaterial(Material{ .mDiffuse = terrain.mMoss }), terrain.mDropped);
            EXPECT_EQ(scene.materials().getRows().size(), 3u);
        }

        /// **`tx_ground` goes with the layer that named it, and its slot comes back.** Only the dead
        /// material's run wore it, and an orphaned run is deliberately not allowed to speak for a
        /// texture — or the image would leak alongside the layers.
        TEST(RtxSceneDescTest, releasingAMaterialGivesBackTheTextureOnlyItWore)
        {
            ReleasedTerrain terrain;
            SceneDesc& scene = terrain.mScene;
            ASSERT_TRUE(terrain.mReleased);

            // One texture went with the material that wore it, and it stopped being an arrival.
            scene.compact();
            EXPECT_EQ(sorted(scene.textures().getFreed()), (std::vector{ terrain.mGround }));
            EXPECT_EQ(
                sorted(scene.textures().getArrived()), (std::vector{ terrain.mStone, terrain.mSand, terrain.mMoss }));

            ASSERT_EQ(scene.textures().getRows().size(), 4u) << "the table shrank, so something was renumbered";
            EXPECT_TRUE(pathOf(scene.textures().getRows()[terrain.mGround]).empty())
                << "a texture nothing wears was kept";

            // The three the survivors wear are untouched, at the indices they were given.
            EXPECT_EQ(pathOf(scene.textures().getRows()[terrain.mStone]), "textures/tx_stone.dds");
            EXPECT_EQ(pathOf(scene.textures().getRows()[terrain.mSand]), "textures/tx_sand.dds");
            EXPECT_EQ(pathOf(scene.textures().getRows()[terrain.mMoss]), "textures/tx_moss.dds");

            // The freed slot is what the next texture takes, and the path lookup went with it: asking
            // for `tx_ground` again is a new arrival rather than a hit on a slot nothing stands in.
            EXPECT_EQ(scene.textures().add(VFS::Path::NormalizedView("textures/tx_ground.dds")), terrain.mGround);
            EXPECT_EQ(scene.textures().getRows().size(), 4u) << "the table grew past a free slot";
            scene.compact();
            EXPECT_EQ(scene.textures().getArrived().back(), terrain.mGround)
                << "a slot taken over was not reported as arriving";
            EXPECT_TRUE(scene.textures().getFreed().empty()) << "a slot taken back was still reported as gone";
        }

        /// **The split that keeps an animated state set from rebuilding the world.**
        ///
        /// A material appearing is one row of a table, a sweep taking one away is not even that, but a
        /// mesh or a texture *appearing* is every acceleration structure in the scene. The mirror reports
        /// them apart: OpenMW's water cycles thirty-two materials a second, and reading that as a world
        /// arriving cost every frame the game had.
        TEST(RtxSceneDescTest, aMaterialChangingIsNotAStructureChanging)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const MaterialIndex first = scene.addMaterial(Material{});

            const StructureRevision structure = scene.getStructureRevision();
            scene.clearArrivals();

            // A second material, which is what a state set with a new address comes to.
            Material other;
            other.mTwoSided = true;
            const MaterialIndex kept = scene.addMaterial(other);

            EXPECT_EQ(scene.getStructureRevision(), structure) << "a material asked for a rebuild";
            EXPECT_EQ(sorted(scene.materials().getWritten()), (std::vector{ kept }))
                << "the row that arrived, and only it";

            // And taking one away again is no shading change at all: nothing stands on the row, so
            // nothing reads it and nothing has to write it.
            scene.clearArrivals();
            Testing::letGoMaterial(scene, first);
            EXPECT_EQ(scene.getStructureRevision(), structure) << "a material let go of asked for a rebuild";
            EXPECT_TRUE(scene.materials().getWritten().empty()) << "a material let go of reported a row to write";

            // **And a mesh going is not the other answer either.** A slot freed in place moves
            // nothing built from the table, so the frame after a cell leaves costs the top level and
            // nothing else.
            const StructureRevision before = scene.getStructureRevision();
            Testing::letGoMesh(scene, mesh);
            EXPECT_EQ(scene.getStructureRevision(), before) << "a cell leaving asked for a rebuild";

            // **The slot freed is taken over, and that is a row again.** A flipbook added
            // and then rewritten on one frame is one row too: the list holds each slot once.
            EXPECT_EQ(scene.addMaterial(Material{}), first) << "a freed slot was not the one handed out";
            scene.setMaterial(first, other);
            EXPECT_EQ(sorted(scene.materials().getWritten()), (std::vector{ first }));

            // A rewrite that changes nothing is not a write, which is what a paused game is.
            scene.clearArrivals();
            scene.setMaterial(first, other);
            EXPECT_TRUE(scene.materials().getWritten().empty()) << "writing back what was there reported a row";
        }

        /// A chunk's layers and weights arrive as the runs they were placed in, and a chunk that leaves
        /// gives its runs back without naming them. **What lets the mask table stay where it is**: a
        /// backend copies the runs, where a flag over the table would have it copy megabytes.
        TEST(RtxSceneDescTest, layersAndMasksArriveAsTheRunsTheyWerePlacedIn)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            const std::array<float, 4> weights{ 1.0f, 0.0f, 0.0f, 1.0f };
            const Rtx::Run mask = scene.materials().addMask(weights);
            EXPECT_EQ(mask, (Rtx::Run{ .mOffset = 0, .mCount = 4 }));
            EXPECT_EQ(runs(scene.materials().getArrivedRuns().mMasks),
                (std::vector<Rtx::Run>{ Rtx::Run{ .mOffset = 0, .mCount = 4 } }));
            {
                const ArrivedRuns& arrived = scene.materials().getArrivedRuns();
                EXPECT_EQ(std::vector<float>(
                              arrived.weightsOf(arrived.mMasks[0]).begin(), arrived.weightsOf(arrived.mMasks[0]).end()),
                    (std::vector<float>{ 1.0f, 0.0f, 0.0f, 1.0f }))
                    << "the weights the hand-over stages, the host's one copy";
            }

            const std::array layers{
                Testing::layerOf(sNoRow, mask, 2, 2),
                Testing::layerOf(sNoRow),
            };
            const Rtx::Run run = scene.materials().addLayers(layers);
            EXPECT_EQ(run, (Rtx::Run{ .mOffset = 0, .mCount = 2 }));
            EXPECT_EQ(runs(scene.materials().getArrivedRuns().mLayers), (std::vector<Rtx::Run>{ run }));

            const MaterialIndex chunk = scene.addMaterial(Material{ .mKind = MaterialKind::Terrain, .mLayers = run });
            scene.clearArrivals();
            EXPECT_TRUE(scene.materials().getArrivedRuns().mMasks.empty());
            EXPECT_TRUE(scene.materials().getArrivedRuns().mLayers.empty());

            // **The weights' room past its bound is cut back to the bound**, and not given back whole for the next
            // band's masks to grow from nothing: one weight past 262,144 of them, a mebibyte, leaves 262,144.
            ArrivedRuns past;
            past.mWeights.resize(ArrivedRuns::sKeptBytes / sizeof(float) + 1);
            past.clear();
            EXPECT_TRUE(past.mWeights.empty());
            EXPECT_EQ(past.mWeights.capacity(), std::size_t{ 262'144 });

            // A second chunk lands past the first: its runs are its own and say where they are.
            const std::array<float, 2> more{ 0.5f, 0.5f };
            EXPECT_EQ(scene.materials().addMask(more), (Rtx::Run{ .mOffset = 4, .mCount = 2 }));
            EXPECT_EQ(runs(scene.materials().getArrivedRuns().mMasks),
                (std::vector<Rtx::Run>{ Rtx::Run{ .mOffset = 4, .mCount = 2 } }));

            const std::array one{ Testing::layerOf(sNoRow, Rtx::Run{ .mOffset = 4, .mCount = 2 }, 2, 1) };
            EXPECT_EQ(scene.materials().addLayers(one), (Rtx::Run{ .mOffset = 2, .mCount = 1 }));
            EXPECT_EQ(runs(scene.materials().getArrivedRuns().mLayers),
                (std::vector<Rtx::Run>{ Rtx::Run{ .mOffset = 2, .mCount = 1 } }));
            scene.clearArrivals();

            // The first chunk goes and its runs go with it — reported to nobody, because nothing
            // reads a run nothing names. The next chunk that fits lands in the hole, and that
            // arrival is what names the run again.
            Testing::letGoMaterial(scene, chunk);
            EXPECT_TRUE(scene.materials().getArrivedRuns().mMasks.empty())
                << "a material let go of reported a run to write";
            EXPECT_TRUE(scene.materials().getArrivedRuns().mLayers.empty());
            EXPECT_TRUE(scene.materials().getWritten().empty());

            EXPECT_EQ(scene.materials().addMask(weights), (Rtx::Run{ .mOffset = 0, .mCount = 4 }))
                << "the freed run was not the one handed out";
            EXPECT_EQ(runs(scene.materials().getArrivedRuns().mMasks),
                (std::vector<Rtx::Run>{ Rtx::Run{ .mOffset = 0, .mCount = 4 } }));

            // **A mask and a layer run let go of before their hand-over are staged by none**: their room is the next
            // arrival's, which two copies into one range would race for.
            const std::array again{ Testing::layerOf(sNoRow, Rtx::Run{ .mOffset = 0, .mCount = 4 }, 2, 2) };
            const MaterialIndex gone = scene.addMaterial(
                Material{ .mKind = MaterialKind::Terrain, .mLayers = scene.materials().addLayers(again) });
            Testing::letGoMaterial(scene, gone);
            EXPECT_TRUE(scene.materials().getArrivedRuns().mMasks.empty()) << "a mask let go of was left to be staged";
            EXPECT_TRUE(scene.materials().getArrivedRuns().mLayers.empty())
                << "a layer run let go of was left to be staged";
            const std::array<float, 4> other{ 0.25f, 0.25f, 0.25f, 0.25f };
            EXPECT_EQ(scene.materials().addMask(other), (Rtx::Run{ .mOffset = 0, .mCount = 4 }));
            const ArrivedRuns& arrived = scene.materials().getArrivedRuns();
            ASSERT_EQ(arrived.mMasks.size(), 1u);
            EXPECT_EQ(arrived.weightsOf(arrived.mMasks[0])[0], 0.25f)
                << "the arrival in the hole staged another's weights";
        }

        /// **A layer that covers its chunk whole has no mask**, a run of nothing at the offset nought a mask may stand
        /// at: a material of one let go of gives back no other's mask, its room or its digest.
        TEST(RtxSceneDescTest, aLayerWithNoMaskGivesBackNoOthersMask)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            scene.keepDigests();
            const std::array<float, 4> weights{ 1.0f, 0.0f, 0.0f, 1.0f };
            const Rtx::Run mask = scene.materials().addMask(weights);
            ASSERT_EQ(mask.mOffset, 0u);
            const std::array masked{ Testing::layerOf(sNoRow, mask, 2, 2) };
            const MaterialIndex kept = scene.addMaterial(
                Material{ .mKind = MaterialKind::Terrain, .mLayers = scene.materials().addLayers(masked) });
            const std::array whole{ Testing::layerOf(sNoRow) };
            ASSERT_TRUE(maskOf(whole[0]).empty());
            ASSERT_EQ(maskOf(whole[0]).mOffset, 0u);
            const MaterialIndex bare = scene.addMaterial(
                Material{ .mKind = MaterialKind::Terrain, .mLayers = scene.materials().addLayers(whole) });

            Testing::letGoMaterial(scene, bare);
            EXPECT_EQ(scene.materials().getMaskDigests().size(), 1u) << "a maskless layer took another's digest";
            EXPECT_EQ(scene.materials().getMaskRuns().getUsed(), 4u) << "a maskless layer gave back another's room";
            EXPECT_EQ(scene.materials().getArrivedRuns().mMasks.size(), 1u);
            Misc::HashState expected;
            expected.add(std::span<const float>(weights));
            EXPECT_EQ(scene.materials().getMaskDigest(mask), expected.getWords());
            Testing::letGoMaterial(scene, kept);
            EXPECT_TRUE(scene.materials().getMaskDigests().empty());
        }

        /// **A placement holds what it stands on.** The mesh and the material a walk's identity let go of
        /// stand while a placement stands on them, and go with it: a placement on a freed row would be
        /// traced against whatever the slot is given next. Hand-counted holds: one, two, then one, then none.
        TEST(RtxSceneDescTest, aPlacementHoldsItsMeshAndMaterialUntilItGoes)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const MaterialIndex material = scene.addMaterial(Material{});
            MeshHold meshHold = scene.holdMesh(mesh, HoldTier::Shown);
            MaterialHold materialHold = scene.holdMaterial(material, HoldTier::Shown);

            const PlacementIndex placed = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });
            EXPECT_EQ(scene.meshes().getHolds(mesh), 2u);
            EXPECT_EQ(scene.materials().getHolds(material), 2u);

            scene.drop(std::move(meshHold));
            scene.drop(std::move(materialHold));
            // The test reads the moved-from object, whose state is what it checks.
            // NOLINTNEXTLINE(bugprone-use-after-move)
            scene.drop(std::move(materialHold));
            EXPECT_EQ(scene.materials().getHolds(material), 1u) << "a hold given back twice took another holder's";
            EXPECT_TRUE(scene.meshes().isLive(mesh)) << "a mesh freed under the placement standing on it";
            EXPECT_TRUE(scene.materials().isLive(material)) << "a material freed under the placement wearing it";
            EXPECT_TRUE(scene.isConsistent());

            scene.dropInstance(placed, Stander::Walk);
            EXPECT_FALSE(scene.meshes().isLive(mesh));
            EXPECT_FALSE(scene.materials().isLive(material));
            EXPECT_TRUE(scene.isEmpty());
        }

        static_assert(sizeof(MeshHold) <= 2 * sizeof(MeshIndex), "a hold is the index it holds and the tier it states");

        /// **A mesh or a pose handed a number that is not finite dies where it is handed over.** The
        /// mirror refuses such a vertex or morph offset and reads a normal, tangent or coordinate as none
        /// and a colour as white, so one here is a producer that skipped it.
        TEST(RtxSceneDescTest, aMeshOrAPoseWithANumberThatIsNotFiniteDies)
        {
            SceneIdentities identities;
            const float nan = std::numeric_limits<float>::quiet_NaN();
            const std::array<osg::Vec3f, 4> placed{ osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, nan, 0.0f),
                osg::Vec3f(1.0f, 1.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f) };
            Testing::expectAssertDies(
                [&] {
                    SceneDesc scene(identities);
                    Testing::addMesh(scene, MeshArrays{ .mPositions = placed, .mIndices = Testing::sQuadIndices });
                },
                "a vertex that is not finite");

            const std::array<osg::Vec3f, 4> tints{ osg::Vec3f(1.0f, 1.0f, 1.0f), osg::Vec3f(1.0f, 1.0f, 1.0f),
                osg::Vec3f(1.0f, 1.0f, std::numeric_limits<float>::infinity()), osg::Vec3f(1.0f, 1.0f, 1.0f) };
            Testing::expectAssertDies(
                [&] {
                    SceneDesc scene(identities);
                    Testing::addMesh(scene,
                        MeshArrays{
                            .mPositions = Testing::sUnitQuad, .mColours = tints, .mIndices = Testing::sQuadIndices });
                },
                "a colour that is not finite");

            std::array<osg::Vec3f, 8> offsets{};
            offsets[5] = osg::Vec3f(0.0f, nan, 0.0f);
            Testing::expectAssertDies(
                [&] {
                    SceneDesc scene(identities);
                    Testing::addMesh(scene,
                        MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices }, {},
                        MorphSpec{ .mOffsets = offsets, .mTargets = 2 });
                },
                "a morph offset that is not finite");

            Testing::expectAssertDies(
                [&] {
                    SceneDesc scene(identities);
                    const std::array<osg::Vec3f, 8> still{};
                    const MeshIndex face = Testing::addMesh(scene,
                        MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices }, {},
                        MorphSpec{ .mOffsets = still, .mTargets = 2 })
                                               .mMesh;
                    const std::array weights{ 1.0f, nan };
                    Testing::poseMorph(
                        scene, face, weights, osg::BoundingBoxf(osg::Vec3f(), osg::Vec3f(1.0f, 1.0f, 1.0f)));
                },
                "a pose that is not finite");

            const std::array<osg::Vec3f, 4> normals{ osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(nan, 0.0f, 1.0f),
                osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(0.0f, 0.0f, 1.0f) };
            Testing::expectAssertDies(
                [&] {
                    SceneDesc scene(identities);
                    Testing::addMesh(scene,
                        MeshArrays{
                            .mPositions = Testing::sUnitQuad, .mNormals = normals, .mIndices = Testing::sQuadIndices });
                },
                "a normal that is not finite");

            const std::array<osg::Vec4f, 4> tangents{ osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f),
                osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f), osg::Vec4f(1.0f, 0.0f, 0.0f, nan),
                osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f) };
            Testing::expectAssertDies(
                [&] {
                    SceneDesc scene(identities);
                    Testing::addMesh(scene,
                        MeshArrays{ .mPositions = Testing::sUnitQuad,
                            .mTangents = tangents,
                            .mIndices = Testing::sQuadIndices });
                },
                "a tangent that is not finite");

            const std::array<osg::Vec2f, 4> coords{ osg::Vec2f(), osg::Vec2f(1.0f, 0.0f),
                osg::Vec2f(1.0f, std::numeric_limits<float>::infinity()), osg::Vec2f(0.0f, 1.0f) };
            Testing::expectAssertDies(
                [&] {
                    SceneDesc scene(identities);
                    Testing::addMesh(scene,
                        MeshArrays{ .mPositions = Testing::sUnitQuad,
                            .mTexCoords = coords,
                            .mIndices = Testing::sQuadIndices });
                },
                "a texture coordinate that is not finite");
            Testing::expectAssertDies(
                [&] {
                    SceneDesc scene(identities);
                    Testing::addMesh(scene,
                        MeshArrays{ .mPositions = Testing::sUnitQuad,
                            .mExtraTexCoords = coords,
                            .mIndices = Testing::sQuadIndices });
                },
                "a texture coordinate that is not finite");
        }

        /// **A hold its holder forgot is named where the holder lets it go**, and not found as a row
        /// that never leaves; and a hold written over while it holds is a hold lost, named where it
        /// is lost.
        TEST(RtxSceneDescTest, aHoldForgottenOrWrittenOverDies)
        {
            SceneIdentities identities;
            Testing::expectAssertDies(
                [&identities] {
                    SceneDesc scene(identities);
                    const MeshHold forgotten = scene.holdMesh(Testing::addQuadMesh(scene), HoldTier::Shown);
                },
                "a hold on a scene row nothing gave back");

            Testing::expectAssertDies(
                [&identities] {
                    SceneDesc scene(identities);
                    const MeshIndex mesh = Testing::addQuadMesh(scene);
                    MeshHold kept = scene.holdMesh(mesh, HoldTier::Shown);
                    kept = scene.holdMesh(mesh, HoldTier::Shown);
                },
                "a hold written over while it still holds");
        }

        /// A hold given back while another stands frees nothing and names nothing, the last one
        /// frees the row it held and no other, and a sprite's texture is the caller's to speak for.
        TEST(RtxSceneDescTest, theLastHoldFreesItsRowAndNothingElse)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const MaterialIndex material = scene.addMaterial(Material{});
            scene.textures().add(VFS::Path::NormalizedView("textures/tx_fire_00.dds"));
            MeshHold meshHold = scene.holdMesh(mesh, HoldTier::Shown);
            MaterialHold materialHold = scene.holdMaterial(material, HoldTier::Shown);

            const StructureRevision was = scene.getStructureRevision();
            scene.clearArrivals();

            scene.drop(scene.holdMesh(mesh, HoldTier::Shown));
            EXPECT_EQ(scene.getStructureRevision(), was);
            EXPECT_TRUE(scene.materials().getWritten().empty());
            EXPECT_TRUE(scene.meshes().getFreed().empty()) << "a hold given back under another freed its row";
            EXPECT_TRUE(scene.textures().getFreed().empty());

            scene.drop(std::move(meshHold));
            EXPECT_EQ(sorted(scene.meshes().getFreed()), (std::vector{ mesh }));
            EXPECT_TRUE(scene.materials().isLive(material)) << "a mesh took a material it does not hold with it";
            scene.drop(std::move(materialHold));

            // A texture nothing has been told to name is nobody's to give back, so it stays — which
            // is what `addTexture` says of a caller that asks for one and then puts it nowhere.
            EXPECT_EQ(scene.textures().getRows().size(), 1u);
            EXPECT_TRUE(scene.textures().getFreed().empty());
        }

        /// A row freed leaves the per-frame lists as the walk left them, because the frame it happens on
        /// is about to be drawn from them: emptying them there left every lamp dark for a frame.
        TEST(RtxSceneDescTest, aFreedRowLeavesTheListsTheWalkFilled)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            Testing::addQuadMesh(scene);
            const MeshIndex going = Testing::addQuadMesh(scene);

            scene.addLight(Light{ .mPosition = osg::Vec3f(1.0f, 2.0f, 3.0f),
                .mIntensity = osg::Vec3f(4.0f, 5.0f, 6.0f),
                .mReach = 256.0f });
            scene.addLight(Light{ .mPosition = osg::Vec3f(-7.0f, 8.0f, 9.0f),
                .mIntensity = osg::Vec3f(1.0f, 1.0f, 1.0f),
                .mReach = 512.0f });

            Testing::letGoMesh(scene, going);
            ASSERT_FALSE(scene.meshes().isLive(going)) << "the second mesh should have gone";

            ASSERT_EQ(scene.lights().size(), 2u) << "a free emptied the light table the walk had just filled";
            EXPECT_EQ(scene.lights()[0].mPosition, osg::Vec3f(1.0f, 2.0f, 3.0f));
            EXPECT_EQ(scene.lights()[0].mReach, 256.0f);
            EXPECT_EQ(scene.lights()[1].mPosition, osg::Vec3f(-7.0f, 8.0f, 9.0f));
            EXPECT_EQ(scene.lights()[1].mReach, 512.0f);

            // Emptying them is still `clearPlacement`'s, which is what the next walk begins with.
            scene.clearPlacement();
            EXPECT_TRUE(scene.lights().empty());
        }

        /// A texture goes with the last material that names it, and not with the first.
        ///
        /// **Counted by the names**, so a texture goes where the last material naming it goes, and
        /// whatever else the frame did is no part of the answer.
        TEST(RtxSceneDescTest, aTextureGoesWithTheLastMaterialThatNamesIt)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const TextureIndex shared = scene.textures().add(VFS::Path::NormalizedView("textures/tx_stone.dds"));
            const TextureIndex lone = scene.textures().add(VFS::Path::NormalizedView("textures/tx_sand.dds"));

            // The companion maps are held as every other map is: `Material::forEachTexture` names
            // them, and a slot missing from it would be freed under the material that wears it. A
            // ground layer's normal map is held beside the layer's diffuse, for the same reason.
            const TextureIndex normal = scene.textures().add(
                VFS::Path::NormalizedView("textures/tx_stone_n.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
            const TextureIndex specular = scene.textures().add(
                VFS::Path::NormalizedView("textures/tx_stone_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
            const TextureIndex layerNormal = scene.textures().add(
                VFS::Path::NormalizedView("textures/tx_sand_nh.dds"), TextureWrap::Repeat, TextureEncoding::Normal);

            const MaterialIndex first = scene.addMaterial(Material{ .mDiffuse = shared });
            const MaterialIndex second = scene.addMaterial(
                Material{ .mDiffuse = shared, .mEmissive = lone, .mNormal = normal, .mSpecular = specular });

            std::array layers{ Testing::layerOf(lone) };
            layers[0].mNormal = layerNormal.at();
            const MaterialIndex ground = scene.addMaterial(
                Material{ .mKind = MaterialKind::Terrain, .mLayers = scene.materials().addLayers(layers) });

            Testing::letGoMaterial(scene, first);

            EXPECT_TRUE(scene.textures().getFreed().empty()) << "a texture another material still names";
            EXPECT_EQ(pathOf(scene.textures().getRows()[shared]), "textures/tx_stone.dds");

            Testing::letGoMaterial(scene, second);
            Testing::letGoMaterial(scene, ground);

            EXPECT_EQ(
                sorted(scene.textures().getFreed()), (std::vector{ shared, lone, normal, specular, layerNormal }));
            EXPECT_TRUE(pathOf(scene.textures().getRows()[shared]).empty());
            EXPECT_TRUE(pathOf(scene.textures().getRows()[lone]).empty());
            EXPECT_TRUE(pathOf(scene.textures().getRows()[normal]).empty());
            EXPECT_TRUE(pathOf(scene.textures().getRows()[specular]).empty());
            EXPECT_TRUE(pathOf(scene.textures().getRows()[layerNormal]).empty());
        }

        /// **The per-frame lists are open until the hand-over and closed until the next clear.** A light
        /// added between the two is one the backend was not handed and the next clear throws away, or,
        /// on a frame that hands over again without clearing, one it hands twice.
        TEST(RtxSceneDescTest, aLightAddedAfterTheHandOverDies)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const std::optional<Light> light = makeLight(osg::Vec3f(1.0f, 1.0f, 1.0f), 10.0f, osg::Vec3f()).value();
            ASSERT_TRUE(light.has_value());

            scene.addLight(*light);
            scene.orderLights();
            Testing::expectAssertDies([&] { scene.addLight(*light); }, "a call out of its turn");

            scene.clearPlacement();
            scene.addLight(*light);
            EXPECT_EQ(scene.lights().size(), 1u);
        }

        static_assert(std::is_move_constructible_v<SceneDesc> && std::is_move_assignable_v<SceneDesc>,
            "a description is moved whole; a table holding a reference to a sibling forbids the assignment");

        /// **A moved description's tables reach its own tables and not the ones it was moved from.** Every
        /// cross-table call goes through the scene, so the same sequence as above, run on a moved scene,
        /// frees the same slots of the moved scene.
        TEST(RtxSceneDescTest, aMovedDescriptionsTablesReachItsOwnTables)
        {
            SceneIdentities identities;
            SceneDesc source(identities);
            Testing::addQuadMesh(source);

            SceneDesc moved = std::move(source);
            EXPECT_EQ(moved.meshes().size(), 1u);

            const TextureIndex texture = moved.textures().add(VFS::Path::NormalizedView("textures/tx_stone.dds"));
            const MaterialIndex material = moved.addMaterial(Material{ .mDiffuse = texture });
            EXPECT_EQ(pathOf(moved.textures().getRows()[texture]), "textures/tx_stone.dds");

            Testing::letGoMaterial(moved, material);
            EXPECT_EQ(sorted(moved.textures().getFreed()), (std::vector{ texture }))
                << "the material's texture was held on another scene's table";
            EXPECT_FALSE(moved.textures().isLive(texture));

            // A rig on the moved scene stands on the moved scene's deformers, and goes with its
            // mesh through them.
            const DeformedMesh added = Testing::addOneBoneBody(
                moved, MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices });
            const DeformerIndex rig = added.mDeformer;
            const MeshIndex body = added.mMesh;
            EXPECT_EQ(moved.deformers().getHolds(rig), 1u);

            Testing::letGoMesh(moved, body);
            EXPECT_EQ(moved.deformers().getHolds(rig), 0u) << "the mesh stood on another scene's deformer";
            EXPECT_FALSE(moved.meshes().isLive(body));
        }

        /// An image with no file behind it takes a slot like any other and gives it back like any other.
        ///
        /// **What a composite baked for a distant terrain chunk is.** Nothing can open it, but it is a slot
        /// a material points at and a backend uploads into, so it lives in the one table, on the one free
        /// list, under the one reference count: a second table would be a second lifetime.
        TEST(RtxSceneDescTest, anImageThatIsNotAFileTakesASlotAndGivesItBack)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            const TextureIndex baked = scene.textures().addGround(MaterialIndex(2), GroundMap::Albedo);
            ASSERT_EQ(baked, TextureIndex(0));

            // Standing, and standing is not free — the path is empty because it has none, which is
            // the same thing a free slot's path says and not the same fact.
            EXPECT_TRUE(scene.textures().isLive(baked));
            EXPECT_TRUE(pathOf(scene.textures().getRows()[baked]).empty()) << "it came from no file";
            EXPECT_EQ(std::get<GroundTexture>(scene.textures().getRows()[baked].mSource).mGroundOf, MaterialIndex(2));
            EXPECT_EQ(scene.textures().getRows()[baked].mEncoding, TextureEncoding::Colour);
            EXPECT_EQ(scene.textures().getRows()[baked].mWrap, TextureWrap::Clamp);

            // The material is what makes two asks for the same ground share one slot.
            EXPECT_EQ(scene.textures().addGround(MaterialIndex(2), GroundMap::Albedo), baked)
                << "the same bake took a second slot";
            EXPECT_EQ(scene.textures().getRows().size(), 1u);

            // A file beside it, so the free list has to hand back the right one.
            const TextureIndex file = scene.textures().add(VFS::Path::NormalizedView("textures/tx_stone.dds"));
            ASSERT_EQ(file, TextureIndex(1));

            scene.drop(scene.holdTexture(baked, HoldTier::Shown));

            EXPECT_FALSE(scene.textures().isLive(baked)) << "nothing names it and it is still standing";
            EXPECT_FALSE(std::holds_alternative<GroundTexture>(scene.textures().getRows()[baked].mSource));
            EXPECT_EQ(sorted(scene.textures().getFreed()), (std::vector{ baked }));

            // And the slot comes back, to a file this time — a freed slot is a row and not a kind.
            const TextureIndex next = scene.textures().add(VFS::Path::NormalizedView("textures/tx_sand.dds"));
            EXPECT_EQ(next, baked) << "the table grew past a free slot";
            EXPECT_EQ(scene.textures().getRows().size(), 2u);
            EXPECT_EQ(pathOf(scene.textures().getRows()[next]), "textures/tx_sand.dds");
            EXPECT_FALSE(std::holds_alternative<GroundTexture>(scene.textures().getRows()[next].mSource))
                << "the slot kept what the last tenant was";

            // The material is free again too, or a bake that came back would find a slot somebody
            // else has.
            const TextureIndex again = scene.textures().addGround(MaterialIndex(2), GroundMap::Albedo);
            EXPECT_EQ(again, TextureIndex(2)) << "a material the table gave back found a slot somebody else has";
            EXPECT_TRUE(scene.textures().isLive(file)) << "the file beside it was never touched";

            // The gloss is a slot of its own beside the albedo, read as data, and its going leaves the
            // albedo where it was found.
            const TextureIndex gloss = scene.textures().addGround(MaterialIndex(2), GroundMap::Gloss);
            EXPECT_EQ(gloss, TextureIndex(3));
            EXPECT_EQ(scene.textures().getRows()[gloss].mEncoding, TextureEncoding::Data);
            scene.drop(scene.holdTexture(gloss, HoldTier::Shown));
            EXPECT_EQ(scene.textures().addGround(MaterialIndex(2), GroundMap::Albedo), again)
                << "the gloss's going took the albedo's entry with it";
        }

        /// A material rewritten gives back what it stopped naming and keeps what it still names.
        ///
        /// **What a flipbook is**: `NifOsg` turns a fire over thirty-two times a second by rewriting one
        /// state set; the material keeps its slot and the image it walked away from does not.
        TEST(RtxSceneDescTest, aMaterialRewrittenGivesBackOnlyWhatItStoppedNaming)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const TextureIndex first = scene.textures().add(VFS::Path::NormalizedView("textures/tx_fire_00.dds"));
            const TextureIndex second = scene.textures().add(VFS::Path::NormalizedView("textures/tx_fire_01.dds"));
            const MaterialIndex material = scene.addMaterial(Material{ .mDiffuse = first });

            scene.setMaterial(material, Material{ .mDiffuse = second });

            EXPECT_EQ(sorted(scene.textures().getFreed()), (std::vector{ first }));
            EXPECT_TRUE(pathOf(scene.textures().getRows()[first]).empty()) << "the frame it left is still named";
            EXPECT_EQ(pathOf(scene.textures().getRows()[second]), "textures/tx_fire_01.dds");

            // **And round again onto a frame it already had.** Taking the new set before giving the
            // old one back is the whole of what stops this: the other order takes the slot to zero,
            // empties its path and hands it to the next thing that asks for one — a texture changing
            // identity under a material that never stopped naming it.
            scene.setMaterial(material, Material{ .mDiffuse = second, .mTwoSided = true });

            EXPECT_EQ(pathOf(scene.textures().getRows()[second]), "textures/tx_fire_01.dds")
                << "a texture the material still names was let go and taken again";
            EXPECT_EQ(sorted(scene.textures().getFreed()), (std::vector{ first })) << "and reported as going";
        }

        /// **A row's tier is the best any hold on it states, and a texture's the best of the materials naming it**: a
        /// material the walk remembers, held kept, keeps its texture kept; a placement wearing it shows it, and the
        /// texture is shown; a picture's placement beside it forces both; the placements gone, both are kept again. A
        /// material added and held by nothing yet keeps its textures kept, and its last drop gives them back from the
        /// tier they stood at. A holder that reads a texture itself forces it.
        TEST(RtxSceneDescTest, aRowsTierIsTheBestItsHoldsStateAndATexturesItsMaterials)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const TextureIndex texture = scene.textures().add(VFS::Path::NormalizedView("textures/tx_stone.dds"));
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const MaterialIndex material = scene.addMaterial(Material{ .mDiffuse = texture });
            EXPECT_EQ(scene.materials().getTier(material), HoldTier::Unheld);
            EXPECT_EQ(scene.textures().getTier(texture), HoldTier::Kept)
                << "a material holds what it names from its add";

            MeshHold remembered = scene.holdMesh(mesh, HoldTier::Kept);
            MaterialHold known = scene.holdMaterial(material, HoldTier::Kept);
            EXPECT_EQ(scene.textures().getHolds(texture), 1u) << "moved, not added: the material's one hold";
            EXPECT_EQ(scene.textures().getTier(texture), HoldTier::Kept);

            const PlacementIndex walked = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });
            EXPECT_EQ(scene.meshes().getTier(mesh), HoldTier::Shown);
            EXPECT_EQ(scene.materials().getTier(material), HoldTier::Shown);
            EXPECT_EQ(scene.textures().getTier(texture), HoldTier::Shown);
            EXPECT_EQ(scene.textures().getHolds(texture), 1u);

            const PlacementIndex pictured
                = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material, .mTier = HoldTier::Forced });
            EXPECT_EQ(scene.meshes().getTier(mesh), HoldTier::Forced);
            EXPECT_EQ(scene.textures().getTier(texture), HoldTier::Forced);

            scene.dropInstance(pictured, Stander::Walk);
            EXPECT_EQ(scene.textures().getTier(texture), HoldTier::Shown);
            scene.dropInstance(walked, Stander::Walk);
            EXPECT_EQ(scene.meshes().getTier(mesh), HoldTier::Kept);
            EXPECT_EQ(scene.textures().getTier(texture), HoldTier::Kept);

            ReadingHold read = scene.holdReading(texture);
            EXPECT_EQ(scene.textures().getTier(texture), HoldTier::Forced);
            scene.drop(std::move(read));

            scene.drop(std::move(known));
            EXPECT_FALSE(scene.materials().isLive(material));
            EXPECT_FALSE(scene.textures().isLive(texture)) << "the material's last drop gave back its texture's hold";
            scene.drop(std::move(remembered));
            EXPECT_TRUE(scene.isEmpty());
        }

        /// A hold speaks for a texture no material can, and the slot goes when the hold does.
        TEST(RtxSceneDescTest, aHeldTextureGoesWhenTheHoldDoesAndNotBefore)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            const TextureIndex sprite = scene.textures().add(VFS::Path::NormalizedView("textures/tx_fire_00.dds"));
            TextureHold held = scene.holdTexture(sprite, HoldTier::Shown);

            // A material taken and let go of beside it, which names nothing, frees nothing of it.
            Testing::letGoMaterial(scene, scene.addMaterial(Material{}));
            EXPECT_EQ(pathOf(scene.textures().getRows()[sprite]), "textures/tx_fire_00.dds");

            scene.drop(std::move(held));

            EXPECT_EQ(sorted(scene.textures().getFreed()), (std::vector{ sprite }));
            EXPECT_TRUE(pathOf(scene.textures().getRows()[sprite]).empty());

            // And the slot is handed out again rather than the table growing.
            EXPECT_EQ(scene.textures().add(VFS::Path::NormalizedView("textures/tx_smoke.dds")), sprite);
            EXPECT_EQ(scene.textures().getRows().size(), 1u);
        }

        /// A mesh's vertices never straddle a block, and the tail one skipped is handed out again.
        ///
        /// **What lets the device hold a list of buffers rather than one.** A single buffer moves when it
        /// grows and every bottom-level structure holds a device address into it; blocked, each block is
        /// allocated once and never moves. The price is the tail, which must go back into circulation.
        /// Hand-computed against a block of 262,144: 200,000 vertices leave 62,144; 100,000 starts the
        /// second block; 60,000 then fits the tail and takes it at 200,000.
        TEST(RtxSceneDescTest, aMeshNeverStraddlesABlockAndTheTailItSkippedIsReused)
        {
            SceneIdentities identities;
            ASSERT_EQ(MeshTable::sVertexBlock, 262144u) << "the arithmetic below is written against this";

            // One buffer, sliced. A block is a quarter of a million vertices and three separate
            // copies of that is memory this test has no use for.
            const std::vector<osg::Vec3f> room(MeshTable::sVertexBlock);
            const std::array<std::uint32_t, 3> triangle{ 0, 1, 2 };

            const auto vertices = [&](std::size_t count) { return std::span(room).first(count); };

            SceneDesc scene(identities);
            const MeshIndex first
                = Testing::addMesh(scene, MeshArrays{ .mPositions = vertices(200000), .mIndices = triangle });
            EXPECT_EQ(scene.meshes().getRows()[first].mVertices.mOffset, 0u);

            const MeshIndex second
                = Testing::addMesh(scene, MeshArrays{ .mPositions = vertices(100000), .mIndices = triangle });
            EXPECT_EQ(scene.meshes().getRows()[second].mVertices.mOffset, MeshTable::sVertexBlock)
                << "a run was laid across a block boundary";
            EXPECT_EQ(scene.meshes().getVertexRuns().getEnd(), std::size_t{ 362144 });

            // And the 62,144 the second one stepped over is a hole like any other.
            const MeshIndex third
                = Testing::addMesh(scene, MeshArrays{ .mPositions = vertices(60000), .mIndices = triangle });
            EXPECT_EQ(scene.meshes().getRows()[third].mVertices.mOffset, 200000u)
                << "the tail of a block was not reused";
            EXPECT_EQ(scene.meshes().getVertexRuns().getEnd(), std::size_t{ 362144 })
                << "a mesh that fitted the tail appended";

            // None of the three crosses a boundary, which is the property rather than the three
            // offsets that happen to demonstrate it.
            for (const MeshIndex mesh : { first, second, third })
            {
                const MeshRange& range = scene.meshes().getRows()[mesh];
                EXPECT_EQ(range.mVertices.mOffset / MeshTable::sVertexBlock,
                    (range.mVertices.mOffset + range.mVertices.mCount - 1) / MeshTable::sVertexBlock)
                    << "mesh " << mesh.at() << " straddles a block";
            }
        }

        /// A mesh longer than a block is refused by name rather than written across two of them.
        ///
        /// **Not an assert on the reader's side, because a vertex count comes out of a content file.** A
        /// straddling run would be a wild write across two device allocations, so the scene says what it
        /// takes (`MeshTable::checkFits`, `SceneDesc::checkPoses`) and a reader asks before `addMesh`.
        TEST(RtxSceneDescTest, aMeshLongerThanABlockIsRefusedByName)
        {
            SceneIdentities identities;
            const std::vector<osg::Vec3f> tooMany(MeshTable::sVertexBlock + 1);
            const std::array<std::uint32_t, 3> triangle{ 0, 1, 2 };

            const Result<void, std::string> pastABlock
                = MeshTable::checkFits(MeshArrays{ .mPositions = tooMany, .mIndices = triangle });
            ASSERT_FALSE(pastABlock.isOk());
            EXPECT_EQ(pastABlock.error(),
                "its " + std::to_string(MeshTable::sVertexBlock + 1) + " vertices and 3 indices are past the "
                    + std::to_string(MeshTable::sVertexBlock) + " and " + std::to_string(MeshTable::sIndexBlock)
                    + " one block of the shared buffers holds");

            // And exactly a block is not too many, so the refusal is a boundary and not a ban.
            const MeshArrays aBlock{ .mPositions = std::span(tooMany).first(MeshTable::sVertexBlock),
                .mIndices = triangle };
            EXPECT_TRUE(MeshTable::checkFits(aBlock).isOk());

            // **The sets past the first are one run too**: two over half a block of vertices are past it, two over
            // half a block exactly are not.
            const std::size_t half = MeshTable::sVertexBlock / 2;
            const std::vector<osg::Vec2f> twoSets(2 * (half + 1));
            const Result<void, std::string> setsPastABlock = MeshTable::checkFits(MeshArrays{
                .mPositions = std::span(tooMany).first(half + 1), .mExtraTexCoords = twoSets, .mIndices = triangle });
            ASSERT_FALSE(setsPastABlock.isOk());
            EXPECT_EQ(setsPastABlock.error(),
                "its " + std::to_string(2 * (half + 1)) + " texture coordinates past its first set are past the "
                    + std::to_string(MeshTable::sVertexBlock) + " one block of their buffer holds");
            EXPECT_TRUE(MeshTable::checkFits(MeshArrays{ .mPositions = std::span(tooMany).first(half),
                                                 .mExtraTexCoords = std::span(twoSets).first(2 * half),
                                                 .mIndices = triangle })
                    .isOk());
            SceneDesc scene(identities);
            Testing::addMesh(scene, aBlock);

            // A deforming mesh is asked the same of the deformer that poses it: a rig or a set of
            // targets of another length than its mesh is refused by name, before any row is made.
            const Result<void, std::string> shortRig = SceneDesc::checkPoses(3, Testing::sUnitQuad.size());
            ASSERT_FALSE(shortRig.isOk()) << "a rig of three vertices on a quad";
            EXPECT_EQ(shortRig.error(), "it has 4 vertices on a rig or morph of 3");
            EXPECT_TRUE(SceneDesc::checkPoses(4, Testing::sUnitQuad.size()).isOk());
        }

        /// A camera is placed from what stands in a region, and the sea is not among it.
        ///
        /// **Two failures, one call.** The sea is one sheet a hundred and fifty cells across, laid down by
        /// the world, so framing everything placed put the eye a million and a half units from a village;
        /// and the ground reaches four cells past the one looked at. A view names a place; this is its extent.
        TEST(RtxSceneDescTest, aRegionsExtentLeavesOutTheSeaAndStopsAtItsOwnEdge)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            const MeshIndex quad = Testing::addQuadMesh(scene);
            const MaterialIndex ground = scene.addMaterial(Material{ .mKind = MaterialKind::Terrain });
            const MaterialIndex sea = scene.addMaterial(Material{ .mKind = MaterialKind::Water });

            // One unit square at the origin, and a sheet ten thousand across under everything.
            scene.addInstance(MeshInstance{ .mMesh = quad, .mMaterial = ground });
            scene.addInstance(MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::scale(10000.0f, 10000.0f, 1.0f)),
                .mMesh = quad,
                .mMaterial = sea });

            const osg::BoundingBoxf everywhere(-1e9f, -1e9f, -1e9f, 1e9f, 1e9f, 1e9f);
            const osg::BoundingBoxf content = scene.getContentBoundsWithin(everywhere);

            ASSERT_TRUE(content.valid());
            EXPECT_FLOAT_EQ(content.xMax(), 1.0f) << "the sea was framed";
            EXPECT_FLOAT_EQ(content.yMax(), 1.0f);

            // **And the region clips.** A chunk straddling the edge contributes where it overlaps
            // rather than dragging the answer out by its whole width, which is what keeps a view of
            // one cell from framing the four cells of ground that reach into it.
            const MeshIndex wide = Testing::addQuadMesh(scene);
            scene.addInstance(MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::scale(100.0f, 1.0f, 1.0f)),
                .mMesh = wide,
                .mMaterial = ground });

            const osg::BoundingBoxf narrow(-1.0f, -1.0f, -1.0f, 4.0f, 4.0f, 4.0f);
            const osg::BoundingBoxf clipped = scene.getContentBoundsWithin(narrow);

            ASSERT_TRUE(clipped.valid());
            EXPECT_FLOAT_EQ(clipped.xMax(), 4.0f) << "a chunk reaching past the edge widened the region";

            // Nothing stands out there, and an empty answer is what says so rather than a box at the
            // origin that a camera would then be placed from.
            EXPECT_FALSE(scene.getContentBoundsWithin(osg::BoundingBoxf(500.0f, 500.0f, 500.0f, 600.0f, 600.0f, 600.0f))
                    .valid());
        }

        /// A mesh's extent follows whatever was written into it, by either writer.
        ///
        /// **The box is kept where the positions are, not measured where asked for**, so both writers owe
        /// it: a skinned body reaches somewhere else every frame it is posed and its vertices are on the
        /// device, and a slot given back reaches nowhere.
        TEST(RtxSceneDescTest, aMeshesExtentFollowsWhateverWasWrittenIntoIt)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);

            const MeshIndex quad = Testing::addOneBoneBody(
                scene, MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices })
                                       .mMesh;
            const MaterialIndex material = scene.addMaterial(Material{});
            const PlacementIndex placed = scene.addInstance(MeshInstance{ .mMesh = quad, .mMaterial = material });

            // The unit square in the xy plane that the fixture is.
            const osg::BoundingBoxf everywhere(-1e9f, -1e9f, -1e9f, 1e9f, 1e9f, 1e9f);
            EXPECT_FLOAT_EQ(scene.getContentBoundsWithin(everywhere).xMin(), 0.0f);
            EXPECT_FLOAT_EQ(scene.getContentBoundsWithin(everywhere).xMax(), 1.0f);

            // The same square three units along x, which is what a pose is: the count a deforming
            // mesh keeps and the places it keeps none of, with the reach the caller read.
            const std::array along{ toGpuBone(osg::Matrixf::translate(3.0f, 0.0f, 0.0f)) };
            Testing::poseRig(
                scene, quad, along, osg::BoundingBoxf(osg::Vec3f(3.0f, 0.0f, 0.0f), osg::Vec3f(4.0f, 1.0f, 0.0f)));

            EXPECT_FLOAT_EQ(scene.getContentBoundsWithin(everywhere).xMin(), 3.0f)
                << "the extent stayed where the first pose put it";
            EXPECT_FLOAT_EQ(scene.getContentBoundsWithin(everywhere).xMax(), 4.0f);

            // And a slot handed back reaches nowhere: an empty answer is what a camera is not
            // placed from. The placement's drop gives back the last hold on its mesh.
            scene.dropInstance(placed, Stander::Walk);
            ASSERT_FALSE(scene.meshes().isLive(quad));
            EXPECT_FALSE(scene.getContentBoundsWithin(everywhere).valid());
        }

    }
}