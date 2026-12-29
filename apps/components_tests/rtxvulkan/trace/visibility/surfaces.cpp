#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Math>
#include <osg/Matrixf>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>

#include <apps/components_tests/rtx/support/displaycurve.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/halfstep.hpp>
#include <apps/components_tests/rtx/support/layers.hpp>
#include <apps/components_tests/rtx/support/sceneholds.hpp>
#include <apps/components_tests/rtx/support/testcamera.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <apps/components_tests/rtxvulkan/support/device/harness.hpp>
#include <apps/components_tests/rtxvulkan/support/device/hostwritten.hpp>
#include <apps/components_tests/rtxvulkan/support/device/memorylimits.hpp>
#include <apps/components_tests/rtxvulkan/support/device/scenestander.hpp>
#include <components/rtx/containers/rowspan.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/frame/frameoptions.hpp>
#include <components/rtx/frame/surfaceview.hpp>
#include <components/rtx/image/alpharange.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/renderer/scenestats.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/meshtable.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sceneroom.hpp>
#include <components/rtx/scene/slot.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/tangent.h>
#include <components/rtx/shaders/visibility.h>
#include <components/rtxvulkan/device/queue/batch.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/frameslots.hpp>
#include <components/rtxvulkan/scene/scenebuffers.hpp>
#include <components/rtxvulkan/scene/toplevelpackpass.hpp>
#include <components/rtxvulkan/shaders/shared/fields.h>
#include <components/rtxvulkan/shaders/shared/tables.h>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>
#include <components/rtxvulkan/trace/spritebin.hpp>
#include <components/rtxvulkan/trace/spritepasses.hpp>
#include <components/vfs/pathutil.hpp>

#include "fixture.hpp"

namespace Rtx::Testing
{
    namespace
    {
        /// The six walls of a cube `half` either way of the origin, every one wearing `walls` but the
        /// one the eye looks at along +Y, which wears `ahead`.
        void addBox(SceneDesc& scene, float half, MaterialIndex walls, MaterialIndex ahead)
        {
            const std::array<std::array<osg::Vec3f, 4>, 6> faces{ {
                sheetAt(half, -half),
                sheetAt(half, half),
                uprightQuadAt(half, -half),
                uprightQuadAt(half, half),
                { osg::Vec3f(-half, -half, -half), osg::Vec3f(-half, half, -half), osg::Vec3f(-half, half, half),
                    osg::Vec3f(-half, -half, half) },
                { osg::Vec3f(half, -half, -half), osg::Vec3f(half, half, -half), osg::Vec3f(half, half, half),
                    osg::Vec3f(half, -half, half) },
            } };
            for (std::size_t face = 0; face < faces.size(); ++face)
                addQuad(scene, faces[face], face == 3 ? ahead : walls);
        }

        /// The tests in this file that ask the tables rather than the picture, so they want a device
        /// where the others want a renderer.
        struct RtxSceneTableTest : DeviceTest
        {
        };

        /// A scene with nothing in it still has a table at every address the frame carries.
        ///
        /// **A null handle at a descriptor is undefined at the dispatch**, and undefined here means a
        /// lost device seconds in, intermittently, with no message. A scene with no textures asks for
        /// no shading maps and a frame with no sprites for no tiles, and a table grown only when what
        /// is wanted does not fit is never made when nothing is wanted. An address of nought in the
        /// frame block is the same mistake one step later. So the owner opens every table when it is
        /// built rather than when something writes to one.
        TEST_F(RtxSceneTableTest, aSceneWithNothingInItStillAddressesATableForEverythingDeclared)
        {
            Device& device = getDevice();
            CommandPool& pool = getPool();

            SceneIdentities identities;

            const SceneDesc empty(identities);

            // No sprites, so no tiles, and the table is still a buffer rather than `VK_NULL_HANDLE`.
            Batch setup(pool);
            const SceneBuffers buffers(device, setup, empty, {}, {}, 1, SceneRoom{ .mPlacements = 1 });
            setup.flush();

            // **Every table this hands out**, empty or not. An address of nought is a table bound as
            // nothing, and an address off what its reference claims is a load the device may split or
            // fault on, with no message either.
            Shaders::GpuTables addressed{};
            buffers.describeTables(FrameSlot{}, addressed);

            // The two the trace's own bin writes, which it hands out the same way, whether or not
            // anything was ever binned into it.
            const SpriteShadePass shading(device);
            const SpriteBinPass binning(device);
            SpriteBin bin(device, shading, binning);
            SpriteTables binned;
            pool.submitAndWait([&](VkCommandBuffer commands) {
                binned = bin.take(commands, SpriteSource{},
                    Testing::makeCamera(osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(), 60.0f, 16, 16, 1000.0f)
                        .mEyes.mWorld);
            });
            addressed.mSprites = binned.mSprites;
            addressed.mSpriteTileList = binned.mTileList;

            struct Named
            {
                const char* mWhat;
                std::uint64_t mAddress;
                std::uint32_t mAlign;
            };
            const std::array<Named, 14> named{ {
                { "the normal blocks", addressed.mNormalBlocks, Shaders::TABLE_ALIGN_BLOCKS },
                { "the tangent blocks", addressed.mTangentBlocks, Shaders::TABLE_ALIGN_BLOCKS },
                { "the texture coordinate blocks", addressed.mTexCoordBlocks, Shaders::TABLE_ALIGN_BLOCKS },
                { "the meshes", addressed.mMeshes, Shaders::TABLE_ALIGN_ROWS },
                { "the instance rows", addressed.mInstances, Shaders::TABLE_ALIGN_ROWS },
                { "the materials", addressed.mMaterials, Shaders::TABLE_ALIGN_MATERIALS },
                { "the materials' maps", addressed.mMaterialMaps, Shaders::TABLE_ALIGN_MATERIALS },
                { "the terrain layers", addressed.mLayers, Shaders::TABLE_ALIGN_LAYERS },
                { "the blend masks", addressed.mMasks, Shaders::TABLE_ALIGN_ROWS },
                { "the lights", addressed.mLights, Shaders::TABLE_ALIGN_ROWS },
                { "the light grid's list", addressed.mLightList, Shaders::TABLE_ALIGN_ROWS },
                { "the sprites", addressed.mSprites, Shaders::TABLE_ALIGN_ROWS },
                { "the emitters", addressed.mEmitters, Shaders::TABLE_ALIGN_ROWS },
                { "the sprite tiles' list", addressed.mSpriteTileList, Shaders::TABLE_ALIGN_ROWS },
            } };

            for (const Named& table : named)
            {
                EXPECT_NE(table.mAddress, 0u) << table.mWhat;
                EXPECT_EQ(table.mAddress % table.mAlign, 0u) << table.mWhat << " at " << table.mAddress;
            }
        }

        /// **The mesh and material tables are made at their room, and grow only past it.** A room of
        /// four rows each, one frame slot: one mesh at the start, then three meshes and three
        /// materials, which fill both rooms with the untextured row, leave the bytes where the
        /// tables were made. One more of each makes each table again at twice its four rows
        /// (`GrowableBuffer::ensure`), the materials' maps beside the materials: 4 · 28 + 4 · (112 + 48) = 752
        /// bytes more.
        TEST_F(RtxSceneTableTest, theMeshAndMaterialTablesHoldTheirRoomAndGrowPastIt)
        {
            SceneIdentities identities;
            constexpr SceneRoom room{ .mMeshes = 4, .mMaterials = 4 };

            // Each quad at a height of its own, so each is a mesh (`SceneDesc::addMesh`).
            SceneDesc scene(identities);
            SceneHolds holds(scene);
            float height = 0.0f;
            const auto addRaised = [&] {
                height += 1.0f;
                const std::array<osg::Vec3f, 4> corners = Testing::unitQuadAt(height);
                return addQuadMesh(scene, corners);
            };
            holds.mesh(addRaised());

            std::vector<MeshIndex> everyMesh;
            Batch setup(getPool());
            SceneBuffers buffers(
                getDevice(), setup, scene, everyRowInto(scene.meshes().getRows().size(), everyMesh), {}, 1, room);
            setup.flush();
            const VkDeviceSize made = buffers.getBytes();

            const auto arriveAndPlace = [&](std::uint32_t count) {
                for (std::uint32_t at = 0; at < count; ++at)
                {
                    holds.mesh(addRaised());
                    holds.material(scene.addMaterial(Material{}));
                }
                Batch arrival(getPool());
                buffers.extend(arrival, scene);
                arrival.flush();
                Testing::flushWriting(
                    getPool(), [&](Uploads& uploads) { buffers.place(scene, {}, {}, FrameSlot{}, uploads); });
                return buffers.getBytes();
            };

            EXPECT_EQ(arriveAndPlace(3), made) << "a table was made again inside its room";
            ASSERT_EQ(scene.meshes().getRows().size(), room.mMeshes);
            ASSERT_EQ(scene.materials().getRows().size() + Shaders::MATERIAL_ROW_FIRST, room.mMaterials);

            EXPECT_EQ(arriveAndPlace(1) - made,
                room.mMeshes * sizeof(Shaders::GpuMesh)
                    + room.mMaterials * (sizeof(Shaders::GpuMaterial) + sizeof(Shaders::GpuMaterialMaps)));
        }

        /// **An arrival under a budget of nought stands where it was handed**: the nearer wall that arrived stands,
        /// drawn blue, and a body posed on a rig beside it stands and is posed again. Two structures and a texture
        /// arrive into the arena's slots residency reserved, which no budget of the device's decides: what fits is the
        /// plan's. A trace that met the wall would draw the far wall's red were its structure left out, and the grey
        /// were its texture refused; it draws the blue.
        TEST_F(RtxVisibilityTest, anArrivalUnderABudgetOfNoughtStandsWhereItWasHanded)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            constexpr std::array<std::uint8_t, 4> redTexel{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> blueTexel{ 0, 0, 255, 255 };
            SceneDesc scene(identities);
            const MeshIndex far = Testing::addMesh(
                scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            const MaterialIndex red
                = scene.addMaterial(Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("red.dds")) });
            scene.addInstance(MeshInstance{ .mMesh = far, .mMaterial = red });

            mRenderer.resize(size, size);
            const TextureData first = describeTexel(redTexel, TextureIndex(0));
            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, std::span(&first, 1));

            // Handed over, as `handScene` ends every hand-over: what arrives next is only what
            // follows. In a frame of its own, ended untraced: the two placements below are the next frame's
            // (`frameOpensMax`).
            scene.clearArrivals();
            mRenderer.skipFrame();

            // Its coordinates run the other way from the far wall's, so it is a mesh of its own; the blue is one texel.
            const std::array<osg::Vec2f, 4> reversedUv{ sQuadUv[2], sQuadUv[3], sQuadUv[0], sQuadUv[1] };
            const MeshIndex near = Testing::addMesh(
                scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = reversedUv, .mIndices = sQuadIndices });
            const MaterialIndex blue = scene.addMaterial(
                Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("blue.dds")) });
            scene.addInstance(MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::translate(0.0f, -50.0f, 0.0f)),
                .mMesh = near,
                .mMaterial = blue });

            const DeformedMesh body = Testing::addOneBoneBody(
                scene, MeshArrays{ .mPositions = Testing::sUnitQuad, .mIndices = Testing::sQuadIndices });
            scene.addInstance(MeshInstance{ .mMesh = body.mMesh });
            Testing::poseByOneBone(scene, body.mMesh, Testing::sUnitQuad, osg::Matrixf::translate(0.0f, 0.0f, 1.0f));

            TextureData second = describeTexel(blueTexel, scene.materials().getRows()[blue].mDiffuse);
            second.mName = "blue";
            {
                const Testing::BudgetLimit none(mProbe.getDevice().getBudget(), 0);
                Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, std::span(&second, 1));
                Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            }

            Testing::poseByOneBone(scene, body.mMesh, Testing::sUnitQuad, osg::Matrixf::translate(0.0f, 0.0f, 2.0f));
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });

            std::vector<std::uint8_t> shown;
            mRenderer.readPixels(shown);
            ASSERT_GT(shown.size(), centre + 2);
            EXPECT_LT(shown[centre], 50) << "the nearer wall was left out, and the far wall's red shows";
            EXPECT_GT(shown[centre + 2], 200) << "the nearer wall's texture did not stand";
        }

        /// One renderer, three scenes, and the number of textures changing under it.
        ///
        /// **A texture arriving must not disturb the ones already uploaded.**
        ///
        /// The array is bindless and a material indexes it by position, so an append that wrote its
        /// descriptor at the wrong element would leave a surface sampling somebody else's texture —
        /// which reads as a plausible picture, not as an error. Rebuilding the whole array instead
        /// was measured at 150 to 225 ms against 12 for every acceleration structure in the scene:
        /// nine tenths of a cell change.
        TEST_F(RtxVisibilityTest, aTextureAppendedLandsInItsOwnSlotAndLeavesTheRestAlone)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            constexpr std::array<std::uint8_t, 4> redTexel{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> blueTexel{ 0, 0, 255, 255 };
            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(
                scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            const MaterialIndex red
                = scene.addMaterial(Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("red.dds")) });

            // Held as a walk's identities hold them, so a material goes where this lets go of it
            // and not with the placement that wore it.
            Testing::SceneHolds holds(scene);
            holds.mesh(mesh);
            holds.material(red);
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = red });

            mRenderer.resize(size, size);
            const TextureData first = describeTexel(redTexel, TextureIndex(0));
            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, std::span(&first, 1));
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });

            // **A hue rather than a pair of exact bytes.** The tone curve rolls a saturated colour
            // off short of the display's end and carries it toward white as it goes, so a full-red
            // texel arrives at 241 with a little blue under it rather than at 255 with none. Which
            // texture a wall wears is still the question, and the channels still answer it.
            std::vector<std::uint8_t> shown;
            const auto wearsRed = [&shown](std::size_t at) { return shown[at] > 200 && shown[at + 2] < 100; };
            const auto wearsBlue = [&shown](std::size_t at) { return shown[at] < 100 && shown[at + 2] > 200; };

            mRenderer.readPixels(shown);
            ASSERT_TRUE(wearsRed(centre)) << "the wall did not start out red";
            ASSERT_EQ(mProbe.getTextureCount(Rtx::SceneSlot::world()), 1u);

            // A second texture and a second material, on a wall nearer the eye. The mesh table is
            // untouched, so this is the append path and not a rebuild.
            const MaterialIndex blue = scene.addMaterial(
                Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("blue.dds")) });
            holds.material(blue);
            scene.addInstance(MeshInstance{ .mTransform = WorldTransform(osg::Matrixf::translate(0.0f, -50.0f, 0.0f)),
                .mMesh = mesh,
                .mMaterial = blue });

            // **The slot the scene gave it**, which is what an arrival carries: a texture is
            // written where it belongs rather than after whatever is already there.
            const TextureIndex blueTexture = scene.materials().getRows()[blue].mDiffuse;
            const TextureData second = describeTexel(blueTexel, blueTexture);
            Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, std::span(&second, 1));
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            EXPECT_EQ(mProbe.getTextureCount(Rtx::SceneSlot::world()), 2u);

            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });
            mRenderer.readPixels(shown);

            // The nearer wall wears the texture that was appended, which is only true if its
            // descriptor went to element one. Written to element zero it would come out red, and
            // written nowhere it would come out as whatever the array holds there — both plausible.
            EXPECT_TRUE(wearsBlue(centre)) << "the near wall wears the texture that was appended";

            // And the first texture is still where it was: move the near wall out of the way and the
            // one behind it has to be red again, sampled from a descriptor nothing rewrote.
            scene.dropInstance(PlacementIndex(1), Stander::Walk);
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });
            mRenderer.readPixels(shown);

            EXPECT_TRUE(wearsRed(centre)) << "the texture already uploaded was disturbed by the append";

            // **And a table with a hole at the end of it.** Letting the near wall's material go
            // frees the texture it wore, and the slot stays in the scene's table until something
            // takes it over — so an array built from what is left has to be as long as the table
            // rather than as long as the descriptions.
            holds.dropMaterial(blue);
            ASSERT_FALSE(scene.textures().isLive(blueTexture));
            ASSERT_EQ(scene.textures().getRows().size(), 2u) << "the table does not shrink";

            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, std::span(&first, 1));

            EXPECT_EQ(mProbe.getTextureCount(Rtx::SceneSlot::world()), 2u)
                << "the array stopped at the last texture it was handed rather than at the table";

            // **And what the report says is what is stood, not how long the table is.** The two are
            // one number until something is freed, so only a route, which frees, tells them apart. One texel, a colour
            // with nothing beside it, at what the device prices its image, is the whole of what is left here.
            EXPECT_EQ(mRenderer.getSceneStats().mTextureCount, 1u);
            const std::optional<ContentPrice> texel
                = mRenderer.priceImage(ImageShape{ .mFormat = first.mFormat, .mWidth = 1, .mHeight = 1, .mLevels = 1 });
            ASSERT_TRUE(texel.has_value());
            EXPECT_EQ(mRenderer.getSceneStats().mTextureBytes, texel->mBytes);

            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });
            mRenderer.readPixels(shown);

            EXPECT_TRUE(wearsRed(centre)) << "the texture that survived lost its slot";

            // **And the same table with the hole at the bottom of it.** A wall in front wearing a
            // texture the scene has put back into the slot the last one gave up, and then the far
            // wall's material goes: what is left is one description naming slot one over a slot zero
            // nothing stands in. An array numbering its descriptions by position would write it at
            // zero, and the wall would sample a descriptor nobody ever wrote.
            const MaterialIndex again = scene.addMaterial(
                Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("blue.dds")) });
            ASSERT_EQ(scene.materials().getRows()[again].mDiffuse, blueTexture) << "the freed slot was not taken over";
            holds.material(again);

            scene.dropInstance(PlacementIndex(0), Stander::Walk);
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = again });

            holds.dropMaterial(red);
            ASSERT_FALSE(scene.textures().isLive(TextureIndex(0)));

            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, std::span(&second, 1));
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });
            mRenderer.readPixels(shown);

            EXPECT_TRUE(wearsBlue(centre)) << "the description landed at its position rather than its slot";
        }

        /// **The report counts the index blocks with the scene's geometry**, which the hits read a
        /// triangle's corners through, and the tables not at all. A quad of six indices beside a mesh of the same four
        /// corners drawing one triangle: nine indices, one block. And the same, with the triangle drawn again and again
        /// to the most whole triangles a block holds, `INDEX_BLOCK - 1` indices: five past a block, so a second.
        /// Nothing else the scene holds grows with its indices, so the two reports stand one block apart: `INDEX_BLOCK
        /// × 4` bytes, 4 MiB.
        TEST_F(RtxVisibilityTest, theReportCountsTheIndexBlocksWithTheGeometry)
        {
            SceneIdentities identities;
            std::vector<std::uint32_t> blockFull(Shaders::INDEX_BLOCK - 1);
            static_assert((Shaders::INDEX_BLOCK - 1) % 3 == 0, "the most whole triangles a block holds");
            for (std::size_t at = 0; at < blockFull.size(); ++at)
                blockFull[at] = static_cast<std::uint32_t>(at % 3);

            const auto geometryBytesOf = [&](std::span<const std::uint32_t> indices) {
                SceneDesc scene(identities);
                scene.addInstance(MeshInstance{ .mMesh = addQuadMesh(scene) });
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(scene, MeshArrays{ .mPositions = sUnitQuad, .mIndices = indices }) });
                Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, {});
                return mRenderer.getSceneStats().mGeometryBytes;
            };

            const std::uint64_t oneBlock = geometryBytesOf(std::span(blockFull).first(3));
            const std::uint64_t twoBlocks = geometryBytesOf(blockFull);
            EXPECT_EQ(twoBlocks - oneBlock, std::uint64_t{ Shaders::INDEX_BLOCK } * sizeof(std::uint32_t))
                << "one block, " << oneBlock << " bytes; two, " << twoBlocks;
        }

        /// **A placement with no material keeps wearing none when a material arrives.** An
        /// untextured row past the materials is the row an arrival takes over, and every placement
        /// still naming it would wear the arrival — a plausible picture of the wrong surface. It
        /// stands first, `Shaders::MATERIAL_ROW_UNTEXTURED`, so a material appended lands past it.
        TEST_F(RtxVisibilityTest, anUntexturedPlacementWearsNothingAfterAMaterialArrives)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(
                scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            Testing::SceneHolds holds(scene);
            holds.mesh(mesh);
            scene.addInstance(MeshInstance{ .mMesh = mesh });

            mRenderer.resize(size, size);
            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, {});
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });

            std::vector<std::uint8_t> untextured;
            mRenderer.readPixels(untextured);

            // Settled, as every hand-over of the world settles it: a placement still on the moved
            // list has its row written again at every hand-over, which would hide the fault.
            scene.placements().advance();
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            scene.placements().advance();

            // A red material arrives and nothing wears it: the row it lands in is the one the
            // untextured placement named.
            constexpr std::array<std::uint8_t, 4> redTexel{ 255, 0, 0, 255 };
            const MaterialIndex red
                = scene.addMaterial(Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("red.dds")) });
            holds.material(red);
            const TextureData arrived = describeTexel(redTexel, scene.materials().getRows()[red].mDiffuse);
            Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, std::span(&arrived, 1));
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });

            std::vector<std::uint8_t> after;
            mRenderer.readPixels(after);
            for (std::size_t channel = 0; channel < 3; ++channel)
                EXPECT_EQ(after[centre + channel], untextured[centre + channel])
                    << "channel " << channel << " of the untextured wall moved when a material arrived";
        }

        /// **A world's material table is made at its room, so arrivals up to it never make it again
        /// on the frame path.** The room holds the untextured row and `sWorldRoom.mMaterials - 1`
        /// materials: arrived and placed twice, so both copies take them, the tables' bytes stand
        /// where the empty world's stood. One material past the room makes each copy again at
        /// twice its size (`GrowableBuffer::ensure`), so the two copies of it and of the maps' table beside it add
        /// `2 · sWorldRoom.mMaterials · (sizeof(GpuMaterial) + sizeof(GpuMaterialMaps))`: 2 · 8192 · 160 = 2,621,440
        /// bytes. Opened
        /// at the world's room as the game's mirror opens its scene: the backend makes its tables at
        /// the room the scene states (`SceneDesc::getRoom`).
        TEST_F(RtxVisibilityTest, aWorldsMaterialTableHoldsItsRoomAndGrowsPastIt)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 8;
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            SceneDesc scene(identities, sWorldRoom);
            Testing::SceneHolds holds(scene);
            const MeshIndex mesh = addQuadMesh(scene);
            holds.mesh(mesh);
            scene.addInstance(MeshInstance{ .mMesh = mesh });

            mRenderer.resize(size, size);
            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, {});
            scene.placements().advance();

            const auto arriveAndPlace = [&](std::uint32_t materials) {
                for (std::uint32_t at = 0; at < materials; ++at)
                    holds.material(scene.addMaterial(Material{}));
                Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, {});
                for (std::int32_t frame = 0; frame < 2; ++frame)
                {
                    Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
                    mProbe.traceFrame(camera, FrameOptions{});
                }
                return mRenderer.getSceneStats().mTableBytes;
            };

            const std::uint64_t empty = arriveAndPlace(0);
            EXPECT_EQ(arriveAndPlace(sWorldRoom.mMaterials - Shaders::MATERIAL_ROW_FIRST), empty)
                << "a copy was made again inside the room";
            ASSERT_EQ(scene.materials().getRows().size() + Shaders::MATERIAL_ROW_FIRST, sWorldRoom.mMaterials);

            const std::uint64_t materialRow = sizeof(Shaders::GpuMaterial) + sizeof(Shaders::GpuMaterialMaps);
            EXPECT_EQ(arriveAndPlace(1) - empty, std::uint64_t{ 2 } * sWorldRoom.mMaterials * materialRow);

            // **The room is the scene's and not the slot's**: the same wall in a world opened at
            // nought makes its tables at what it holds, under the room's by at least the two copies
            // of the material room.
            SceneDesc bare(identities);
            Testing::SceneHolds bareHolds(bare);
            const MeshIndex bareMesh = addQuadMesh(bare);
            bareHolds.mesh(bareMesh);
            bare.addInstance(MeshInstance{ .mMesh = bareMesh });
            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), bare, {});
            EXPECT_LT(
                mRenderer.getSceneStats().mTableBytes + std::uint64_t{ 2 } * sWorldRoom.mMaterials * materialRow, empty)
                << "a world opened at nought was made at the world's room";

            // **What the structures work in is counted beside the tables**: at the least the rows
            // by slot, a `TopLevelPackPass::Row` a slot in each of the two
            // copies, and nought where nothing is placed is no scene at all.
            const Rtx::SceneStats& held = mRenderer.getSceneStats();
            EXPECT_GE(held.mWorkBytes, std::uint64_t{ 2 } * held.mInstanceSlots * sizeof(TopLevelPackPass::Row));
        }

        /// **The pass is built once and kept, because building one compiles a shader** — so the set
        /// layout the bindless array declares cannot depend on how many textures a cell holds. A scene
        /// with a different count would produce a layout the kept pipeline layout does not accept,
        /// and the frame would come out looking right while the layers said
        /// `VUID-vkCmdBindDescriptorSets-pDescriptorSets-00358` — which only two scenes drawn one
        /// after the other can show.
        ///
        /// Half the assertion is the fixture's: `TearDown` fails on any validation error, and this
        /// is a defect that shows up there before it shows up in a pixel.
        TEST_F(RtxVisibilityTest, aSceneChangingItsTextureCountStillBindsAgainstTheKeptPass)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            // No textures at all, so the array is allocated with nothing in it. The tests'
            // grey of 0.5 encoded: `1.055 * 0.5^(1/2.4) - 0.055` is 0.735, or 187 of 255.
            const Frame plain = shoot(makeWall(identities), {}, camera, size, Shot{ .mShow = SurfaceView::Albedo });
            EXPECT_EQ(plain.mHits, size * size);
            EXPECT_NEAR(plain.byte(centre), 187, 1);

            // The same wall carrying two textures. Two and not one, because an empty array is
            // allocated a slot anyway — a scene of none and a scene of one ask for the same thing,
            // and it takes a second texture for the counts to differ at all.
            //
            // Red is the diffuse and is what the albedo view shows; the green is emissive, which
            // that view does not read, so it is here to be counted rather than to be seen.
            constexpr std::array<std::uint8_t, 4> redTexel{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> greenTexel{ 0, 255, 0, 255 };
            const std::array<TextureData, 2> textures{ describeTexel(redTexel), describeTexel(greenTexel) };

            // The same wall, and it needs texture coordinates that `makeWall` has no use for.
            SceneDesc textured(identities);
            const MeshIndex mesh = Testing::addMesh(
                textured, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            const MaterialIndex material = textured.addMaterial(
                Material{ .mDiffuse = textured.textures().add(VFS::Path::NormalizedView("red.dds")),
                    .mEmissive = textured.textures().add(VFS::Path::NormalizedView("green.dds")) });
            textured.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

            const Frame shown = shoot(textured, textures, camera, size, Shot{ .mShow = SurfaceView::Albedo });
            EXPECT_EQ(shown.mHits, size * size);
            EXPECT_EQ(shown.byte(centre), 255) << "red";
            EXPECT_EQ(shown.byte(centre + 1), 0) << "green";
            EXPECT_EQ(shown.byte(centre + 2), 0) << "blue";

            // And back down to none, which is the direction a cell change actually takes when a
            // player walks out of a rich interior.
            const Frame again = shoot(makeWall(identities), {}, camera, size, Shot{ .mShow = SurfaceView::Albedo });
            EXPECT_EQ(again.mHits, size * size);
            EXPECT_EQ(again.bytes(), plain.bytes());
        }

        /// A mesh in the second block of the shared buffers is shaded out of the second block.
        ///
        /// **Nothing the game loads reaches this.** Balmora is 165,536 vertices and 589,869 indices
        /// against blocks of 262,144 and 1,048,576, so every scene this fork has ever rendered lives
        /// in block zero and `id / VERTEX_BLOCK` has never been anything but zero. Blocking exists
        /// for what happens when it is not, and the only thing that can say whether that works is a
        /// scene built to cross the boundary.
        ///
        /// The filler is one degenerate triangle carrying a whole block of vertices, and it is never
        /// instanced — so the two scenes hand the tracer the same instance, the same material and
        /// the same texture, and differ in nothing but where the wall's vertices sit. The allocator
        /// will not let a run straddle a block, so a mesh that does not fit the tail starts the next
        /// one.
        TEST_F(RtxVisibilityTest, aMeshInTheSecondBlockIsShadedOutOfTheSecondBlock)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            // **Lit, and lit from the side.** An unlit wall is the same black whatever its normals
            // and its texture came to, which is a test that cannot fail. The sun crosses the face
            // rather than facing it, so the tilt below is the whole of what decides each pixel.
            camera.mSun = Shaders::sunSource(osg::Vec3f(-1.0f, -0.2f, 0.0f), osg::Vec3f(3.0f, 3.0f, 3.0f));

            // **Four different texels, so a texture coordinate read out of the wrong block shows.**
            // A flat texture gives the same pixel whatever the coordinates came to, and this test
            // would then pass with the coordinate table unread.
            constexpr std::array<std::uint8_t, 16> corners{
                255,
                0,
                0,
                255, //
                0,
                255,
                0,
                255, //
                0,
                0,
                255,
                255, //
                255,
                255,
                0,
                255,
            };
            constexpr MipLevel one{ 0, 2, 2 };
            const TextureData painted{
                .mFormat = TextureFormat::Rgba8Unorm,
                .mWidth = 2,
                .mHeight = 2,
                .mBytes = std::as_bytes(std::span(corners)),
                .mLevels = std::span(&one, 1),
            };

            // **Tilted away from the face they sit on, for the same reason.** A shading normal equal
            // to the geometric one is a normal the shader can lose without the picture moving: it
            // falls back to the geometry whenever what it read is degenerate, which is exactly what
            // an unwritten block holds.
            const std::array<osg::Vec3f, 4> quadNormals{
                osg::Vec3f(-0.6f, -0.8f, 0.0f),
                osg::Vec3f(0.6f, -0.8f, 0.0f),
                osg::Vec3f(0.6f, -0.8f, 0.0f),
                osg::Vec3f(-0.6f, -0.8f, 0.0f),
            };

            const auto addWall = [&](SceneDesc& scene) {
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mNormals = quadNormals,
                        .mTexCoords = sQuadUv,
                        .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(
                    Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("corners.dds")) });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });
                return mesh;
            };

            SceneDesc single(identities);
            const MeshIndex alone = addWall(single);
            ASSERT_EQ(single.meshes().getRows()[alone].mVertices.mOffset, 0u);

            // **One filler that fills both blocks**, because the vertex and index tables are blocked
            // at different sizes and a mesh pushed past one is not thereby past the other.
            SceneDesc crossed(identities);
            const std::vector<osg::Vec3f> fillerVertices(MeshTable::sVertexBlock, osg::Vec3f(0.0f, 0.0f, 0.0f));

            // The largest whole number of triangles a block holds, so what is left of it is one
            // index and the wall's six cannot fit.
            std::vector<std::uint32_t> fillerIndices(static_cast<std::size_t>(MeshTable::sIndexBlock / 3) * 3);
            for (std::size_t at = 0; at < fillerIndices.size(); ++at)
                fillerIndices[at] = static_cast<std::uint32_t>(at % 3);

            Testing::addMesh(crossed, MeshArrays{ .mPositions = fillerVertices, .mIndices = fillerIndices });
            const MeshIndex beyond = addWall(crossed);

            // Hand-computed: the filler is a whole vertex block, so the wall starts the next one;
            // and 1,048,575 of 1,048,576 indices leaves a tail of one, which six will not fit into.
            // Asserted, because a test whose subject quietly moved back into block zero would pass
            // while testing nothing.
            ASSERT_EQ(crossed.meshes().getRows()[beyond].mVertices.mOffset, MeshTable::sVertexBlock);
            ASSERT_EQ(crossed.meshes().getRows()[beyond].mIndices.mOffset, MeshTable::sIndexBlock);

            Frame alonePixels;
            Frame crossedPixels;
            alonePixels = shoot(single, std::span(&painted, 1), camera, size);
            EXPECT_EQ(alonePixels.mHits, size * size);
            crossedPixels = shoot(crossed, std::span(&painted, 1), camera, size);
            EXPECT_EQ(crossedPixels.mHits, size * size);

            EXPECT_EQ(crossedPixels.bytes(), alonePixels.bytes())
                << "the wall shaded differently once its vertices moved into the second block";
        }

        /// One linear-128 texel, for a test whose subject is not the texture.
        constexpr std::array<std::uint8_t, 4> sGreyTexel{ 128, 128, 128, 255 };

        /// One that is red alone, for a test reading what a second surface put on a pixel: whatever
        /// it adds lands in a channel the grey one leaves where it was.
        constexpr std::array<std::uint8_t, 4> sRedTexel{ 255, 0, 0, 255 };

        /// The surface's own normal and albedo reach the channels the filter reads: through the
        /// normal's code and the albedo channel's halves.
        ///
        /// **An oblique normal, because a cardinal one packs exactly and proves nothing about the
        /// fold.** The wall is turned thirty degrees about z and twenty about x, so its normal has
        /// three non-zero components and lands off every axis of the octahedron's square. The code is
        /// made once, by the shading, and stored as it was packed, so the read-back is held to its
        /// one rounding: half a step of `1 / 2047` moves the point on the octahedron by at most
        /// `sqrt(1.5) / 2047`, and the projection onto the sphere stretches that by at most
        /// `sqrt(3)`, so `sqrt(4.5) / 2047`, about `1.0363e-3`. The albedo is the ladder texture's finest level, 40 of
        /// 255, which is a byte a half carries exactly.
        TEST_F(RtxVisibilityTest, theSurfaceChannelCarriesTheNormalAndTheAlbedoAsTheSurfaceHasThem)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;

            TestTexture ladder;
            paintMipLadder(ladder);
            const std::span<const TextureData> textures(&ladder.mData, 1);

            const osg::Matrixf turned = osg::Matrixf::rotate(osg::DegreesToRadians(20.0f), osg::Vec3f(1.0f, 0.0f, 0.0f))
                * osg::Matrixf::rotate(osg::DegreesToRadians(30.0f), osg::Vec3f(0.0f, 0.0f, 1.0f));
            const osg::Vec3f expected = osg::Matrixf::transform3x3(osg::Vec3f(0.0f, -1.0f, 0.0f), turned);

            // The four-hundred-unit wall and not the card that just fills the frame: turned, the
            // card's corners leave it.
            std::array<osg::Vec3f, 4> positions = sWallQuad;
            for (osg::Vec3f& corner : positions)
                corner = osg::Matrixf::transform3x3(corner, turned);
            const std::array<osg::Vec3f, 4> normals{ expected, expected, expected, expected };

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(scene,
                MeshArrays{
                    .mPositions = positions, .mNormals = normals, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            const MaterialIndex material
                = scene.addMaterial(Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("mip.dds")) });
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);

            // A level down, because the turned card is seen obliquely and its cone would read a
            // third of a level into the ladder's next grey; the claim is the channels, not the level.
            const Frame frame = shoot(scene, textures, camera, size, Shot{ .mLevelEpsilon = -1.0f });
            ASSERT_EQ(frame.mHits, size * size) << "the turned card fills the frame";

            std::vector<float> surface;
            mProbe.readChannel(Channel::Surface, surface);
            const osg::Vec3f normal = Shaders::unpackSurfaceNormal(surface[centreOf(size) * 2]);
            const float bound = std::sqrt(4.5f) / 2047.0f + 1e-6f;
            EXPECT_LE((normal - expected).length(), bound) << normal.x() << ' ' << normal.y() << ' ' << normal.z();

            const std::size_t at = centreValueOf(size);
            std::vector<float> albedo;
            mProbe.readChannel(Channel::Albedo, albedo);
            EXPECT_NEAR(albedo[at], 40.0f / 255.0f, 1e-3f);
            EXPECT_NEAR(albedo[at + 1], 40.0f / 255.0f, 1e-3f);
            EXPECT_NEAR(albedo[at + 2], 40.0f / 255.0f, 1e-3f);
        }

        /// **A groundcover card's normal, authored pointing up as the ground's, stays up on the card's back, where any
        /// other surface's turns round.** An upright two-sided wall facing -Y, seen from +Y, its normals
        /// `(0, -0.2, 1) / sqrt(1.04)`: up and a little toward its front, so on the back the ray meets it stands on the
        /// wrong side of the plane `(0, 1, 0)` by `0.2 / sqrt(1.04)`. Turned round it is `(0, 0.2, -1) / sqrt(1.04)`,
        /// pointing down; groundcover's, mirrored through the plane, is `(0, 0.2, 1) / sqrt(1.04)`: its part through
        /// the card flipped and its up kept. Held to the code's one rounding, as the oblique wall above is.
        TEST_F(RtxVisibilityTest, aGroundcoverCardsUpNormalStaysUpOnItsBackWhereAnotherSurfacesTurnsRound)
        {
            constexpr std::uint32_t size = 64;
            TestTexture ladder;
            paintMipLadder(ladder);
            const std::span<const TextureData> textures(&ladder.mData, 1);

            const float length = std::sqrt(1.04f);
            const osg::Vec3f authored = osg::Vec3f(0.0f, -0.2f, 1.0f) / length;
            const std::array<osg::Vec3f, 4> normals{ authored, authored, authored, authored };
            const float bound = std::sqrt(4.5f) / 2047.0f + 1e-6f;

            const auto normalSeen = [&](const bool groundcover) {
                SceneIdentities identities;
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mNormals = normals,
                        .mTexCoords = sQuadUv,
                        .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(
                    Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("mip.dds")),
                        .mTwoSided = true,
                        .mGroundcover = groundcover });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, 100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);
                const Frame frame = shoot(scene, textures, camera, size, Shot{ .mLevelEpsilon = -1.0f });
                EXPECT_EQ(frame.mHits, size * size) << "the wall's back fills the frame";

                std::vector<float> surface;
                mProbe.readChannel(Channel::Surface, surface);
                return Shaders::unpackSurfaceNormal(surface[centreOf(size) * 2]);
            };

            const osg::Vec3f turned = normalSeen(false);
            const osg::Vec3f down = osg::Vec3f(0.0f, 0.2f, -1.0f) / length;
            EXPECT_LE((turned - down).length(), bound) << turned.x() << ' ' << turned.y() << ' ' << turned.z();

            const osg::Vec3f mirrored = normalSeen(true);
            const osg::Vec3f up = osg::Vec3f(0.0f, 0.2f, 1.0f) / length;
            EXPECT_LE((mirrored - up).length(), bound) << mirrored.x() << ' ' << mirrored.y() << ' ' << mirrored.z();
        }

        /// The vertex colour a hit lands on, and which of the two albedos the content's mode says it
        /// replaces.
        ///
        /// **The tint replaces the material's own colour rather than multiplying it**, which is
        /// what `glColorMaterial(GL_AMBIENT_AND_DIFFUSE)` does and what the game's own shader reads
        /// through `getDiffuseColor` and `getAmbientColor`. `Diffuse` and `Ambient` replace one of
        /// the two, and the other stays the material's, white here.
        ///
        /// The texture is a linear 128, which is 0.50196 and encodes to 188. A quad whose four
        /// vertices carry one colour interpolates to that colour everywhere, so the arithmetic is
        /// one multiply a channel: 0.5, 1 and 0.25 of 0.50196 are 0.25098, 0.50196 and 0.12549,
        /// which encode to 137, 188 and 99. The diffuse albedo is read off the picture and the
        /// ambient one off its channel, encoded the same way.
        ///
        /// **What tints a model is the colour's hue taken toward the colour whole by
        /// `VERTEX_COLOUR_SHARE`** (`tintOf`), `s` here: the same colour at half its brightness,
        /// `(0.25, 0.5, 0.125)`, has the hue `(0.5, 1, 0.25)` and tints by it times `1 - s / 2`; black,
        /// which has no hue, by white times `1 - s`. A colour at a brightness of one is its own hue, so
        /// the share leaves it alone and the bytes above hold whatever it is set to.
        TEST_F(RtxVisibilityTest, aVertexColourTintsTheAlbedoWhereTheContentAsksAndNowhereElse)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);
            const TextureData grey = describeTexel(sGreyTexel);

            const std::array<osg::Vec3f, 4> tint{ osg::Vec3f(0.5f, 1.0f, 0.25f), osg::Vec3f(0.5f, 1.0f, 0.25f),
                osg::Vec3f(0.5f, 1.0f, 0.25f), osg::Vec3f(0.5f, 1.0f, 0.25f) };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto albedoUnder = [&](VertexColour mode, std::span<const osg::Vec3f> colours) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mTexCoords = sQuadUv,
                        .mColours = colours,
                        .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds")), .mVertexColour = mode });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame
                    = shoot(scene, std::span(&grey, 1), camera, size, Shot{ .mShow = SurfaceView::Albedo });
                EXPECT_EQ(frame.mHits, size * size);

                std::vector<float> ambient;
                mProbe.readChannel(Channel::AmbientAlbedo, ambient);
                return std::array<std::int32_t, 6>{ frame.byte(centre), frame.byte(centre + 1), frame.byte(centre + 2),
                    encodeSrgb(ambient[centre]), encodeSrgb(ambient[centre + 1]), encodeSrgb(ambient[centre + 2]) };
            };

            const std::array<std::int32_t, 6> plain{ 188, 188, 188, 188, 188, 188 };
            EXPECT_EQ(albedoUnder(VertexColour::None, tint), plain) << "the content said the colours mean nothing";
            EXPECT_EQ(
                albedoUnder(VertexColour::Tint, tint), (std::array<std::int32_t, 6>{ 137, 188, 99, 137, 188, 99 }));
            EXPECT_EQ(
                albedoUnder(VertexColour::Diffuse, tint), (std::array<std::int32_t, 6>{ 137, 188, 99, 188, 188, 188 }));
            EXPECT_EQ(
                albedoUnder(VertexColour::Ambient, tint), (std::array<std::int32_t, 6>{ 188, 188, 188, 137, 188, 99 }));
            EXPECT_EQ(albedoUnder(VertexColour::Glow, tint), plain) << "a glow is not a tint";

            // A mesh that brought no colour is white in the shared buffer, so the tint the shader
            // applies to it is the one that changes nothing.
            EXPECT_EQ(albedoUnder(VertexColour::Tint, {}), plain);

            const float share = Shaders::VERTEX_COLOUR_SHARE;
            const auto tintedBy = [](const osg::Vec3f& tint) {
                const auto byte
                    = [&](std::int32_t channel) -> std::int32_t { return encodeSrgb(128.0f / 255.0f * tint[channel]); };
                return std::array<std::int32_t, 6>{ byte(0), byte(1), byte(2), byte(0), byte(1), byte(2) };
            };
            const osg::Vec3f half(0.25f, 0.5f, 0.125f);
            EXPECT_EQ(albedoUnder(VertexColour::Tint, std::array<osg::Vec3f, 4>{ half, half, half, half }),
                tintedBy(osg::Vec3f(0.5f, 1.0f, 0.25f) * (1.0f - share / 2.0f)))
                << "the brightness baked into the colour is taken in at the share";
            const osg::Vec3f black;
            EXPECT_EQ(albedoUnder(VertexColour::Tint, std::array<osg::Vec3f, 4>{ black, black, black, black }),
                tintedBy(osg::Vec3f(1.0f, 1.0f, 1.0f) * (1.0f - share)))
                << "black has no hue, and darkens white by the share";
        }

        /// The glow the mode names is the material's own glow said another way.
        ///
        /// **Two frames rather than a figure**, because what a glow is worth depends on the
        /// ambient, the sky and `shownWhite` — and none of that is what this is about. A
        /// material carrying the colour and a mesh carrying it are the same surface, so the two
        /// renders are the same frame.
        TEST_F(RtxVisibilityTest, aVertexGlowIsTheMaterialsOwnEmissiveColourSaidPerVertex)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            const osg::Vec3f glow(0.75f, 0.5f, 0.25f);
            const TextureData grey = describeTexel(sGreyTexel);

            const std::array<osg::Vec3f, 4> colours{ glow, glow, glow, glow };

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto render = [&](VertexColour mode, const osg::Vec3f& emissive, std::vector<std::uint8_t>& pixels) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mTexCoords = sQuadUv,
                        .mColours = colours,
                        .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(
                    Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds")),
                        .mEmissiveColour = emissive,
                        .mVertexColour = mode });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame = shoot(scene, std::span(&grey, 1), camera, size);
                EXPECT_EQ(frame.mHits, size * size);
                pixels = frame.bytes();
            };

            std::vector<std::uint8_t> stated;
            std::vector<std::uint8_t> perVertex;
            std::vector<std::uint8_t> unlit;
            render(VertexColour::None, glow, stated);
            render(VertexColour::Glow, osg::Vec3f(), perVertex);
            render(VertexColour::None, osg::Vec3f(), unlit);

            EXPECT_EQ(perVertex, stated) << "the vertex colour stands in for the material's own";
            EXPECT_NE(perVertex, unlit) << "and a surface that glows is not the surface that does not";
        }

        /// A four-texel sheet with a different colour in each quadrant, for the two tests that
        /// ask which part of a map a hit read: red at (0, 0), green at (1, 0), blue at (0, 1) and
        /// white at (1, 1), in texel rows, row nought first.
        constexpr std::array<std::uint8_t, 16> sQuadrants{
            255, 0, 0, 255, // (0, 0)
            0, 255, 0, 255, // (1, 0)
            0, 0, 255, 255, // (0, 1)
            255, 255, 255, 255 // (1, 1)
        };

        /// The environment sheet is added past the albedo, indexed by the eye's own reflection
        /// off the surface: `objects.vert`'s sphere map, in the frame camera's basis.
        ///
        /// **The centre pixel is exact and the corners say which way the sheet is turned.** A ray
        /// straight down the axis reflects straight back, which lands on the middle of the sheet —
        /// the bilinear mean of all four quadrants, `(0.5, 0.5, 0.5)` — so what the sheet adds
        /// there is `shownWhite * 0.5 * tint`, which under a tint of `(1, 0.5, 0.25)` is
        /// `shownWhite * (0.5, 0.25, 0.125)`. A ray up and to the right of the axis reflects
        /// up and to the right, which lands past the middle in `u` and in `v`: more of the second
        /// column than a ray up and to the left reads, which is more green, and more of the second
        /// row than a ray down and to the left reads, which is more blue. Under the tint every
        /// channel keeps its sign.
        TEST_F(RtxVisibilityTest, anEnvironmentSheetIsAddedPastTheAlbedoWhereTheEyesReflectionLands)
        {
            SceneIdentities identities;
            // Odd, so the centre pixel's own centre is on the axis and the reflection lands on the
            // middle of the sheet exactly; at an even size it is half a pixel off and reads a
            // sixtieth more of one quadrant than the others.
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            const TextureData grey = describeTexel(sGreyTexel, TextureIndex(0));
            TestTexture sheet;
            paintFlat(sheet, 2, sQuadrants, "sheet");
            sheet.mData.mSlot = TextureIndex(1);
            const std::array<TextureData, 2> textures{ grey, sheet.mData };

            const osg::Vec3f tint(1.0f, 0.5f, 0.25f);
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto render = [&](bool sheeted, std::vector<float>& radiance, bool lit = false,
                                    SurfaceView show = SurfaceView::Shaded) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds"));
                const TextureIndex environment = scene.textures().add(VFS::Path::NormalizedView("sheet.dds"));
                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = diffuse,
                    .mEnvironment = sheeted ? environment : sNoRow,
                    .mEnvironmentColour = tint,
                });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame
                    = shoot(scene, textures, camera, size, Shot{ .mShow = show, .mLitEnvironmentMaps = lit });
                EXPECT_EQ(frame.mHits, size * size);
                radiance = frame.mRadiance;
            };

            std::vector<float> with;
            std::vector<float> without;
            render(true, with);
            render(false, without);

            const auto addedAt = [&](std::size_t pixel) {
                return osg::Vec3f(with[pixel * 4] - without[pixel * 4], with[pixel * 4 + 1] - without[pixel * 4 + 1],
                    with[pixel * 4 + 2] - without[pixel * 4 + 2]);
            };

            const osg::Vec3f middle = addedAt(centre / 4);
            EXPECT_NEAR(middle.x(), shownWhite() * 0.5f, 1.0e-3f);
            EXPECT_NEAR(middle.y(), shownWhite() * 0.25f, 1.0e-3f);
            EXPECT_NEAR(middle.z(), shownWhite() * 0.125f, 1.0e-3f);

            const osg::Vec3f upRight = addedAt(std::size_t{ 3 } * size + 29);
            const osg::Vec3f upLeft = addedAt(std::size_t{ 3 } * size + 3);
            const osg::Vec3f downLeft = addedAt(std::size_t{ 29 } * size + 3);
            EXPECT_GT(upRight.y(), upLeft.y()) << "a reflection to the right reads the sheet's second column";
            EXPECT_GT(upLeft.z(), downLeft.z()) << "a reflection upward reads the sheet's second row";

            // **Lit, the sheet is colour the light falls on**, as `apply lighting to environment
            // maps` makes it under the rasterizer: the albedo is the wall's and the sheet's own
            // colour, the light it added above over what the eye sees the original's one as (`shownWhite`), held at
            // one; and it adds no light of its own.
            std::vector<float> litAlbedo;
            std::vector<float> plainAlbedo;
            render(true, litAlbedo, true, SurfaceView::Albedo);
            render(false, plainAlbedo, true, SurfaceView::Albedo);
            for (const std::size_t pixel : { centre / 4, std::size_t{ 3 } * size + 29, std::size_t{ 29 } * size + 3 })
                for (std::size_t channel = 0; channel < 3; ++channel)
                {
                    const float added = addedAt(pixel)[static_cast<std::int32_t>(channel)] / shownWhite();
                    const float plain = plainAlbedo[pixel * 4 + channel];
                    EXPECT_NEAR(litAlbedo[pixel * 4 + channel], std::min(plain + added, 1.0f), 1e-5f)
                        << "pixel " << pixel << " channel " << channel;
                }

            std::vector<float> litShaded;
            render(true, litShaded, true);
            EXPECT_NE(litShaded, with) << "the sheet lit and not glowing";
        }

        /// A sphere-mapped sheet is read at the level its own coordinates ask for, and the mesh's
        /// texture coordinates have nothing to do with it.
        ///
        /// **Two quads of one shape, differing only in how far their vertex normals lean.** The
        /// sheet is a mip ladder, so the value a pixel comes back with names the level it sampled.
        /// Everything but the normals is shared — the triangle, the camera, the cone, the angle the
        /// plane presents — so what the two levels differ by is the closed form and nothing else.
        ///
        /// **The form.** `spherePoint` takes the sheet area of a triangle to be `cos / 4` of the
        /// solid angle its vertex normals span. Normals fanned as `(k x / h, -1, k z / h)` over a
        /// quad of half-extent `h` span `4 k^2 / (1 + 2 k^2)`, the same for either triangle, and at
        /// the middle pixel the cosine is one: the ray is the axis and the interpolated normal there
        /// is `(n0 + n2) / 2`, which is `(0, -1, 0)` however far the corners lean. So `k = 1/5`
        /// spans `4/27` and `k = 2/sqrt(19)` spans `16/27`, four times it, and a level is half a
        /// logarithm of an area — exactly one level apart.
        ///
        /// **And the level itself, which the ratio alone would not pin.** Four times the span is one
        /// level coarser whatever constant the area carries, so the gentler quad's own level is what
        /// says the constant is `cos / 4` and not something else. Its sheet area is `0.25 * 4/27`,
        /// which is `1/27`; the triangle covers `4 h^2 = 1024` of the world; the cone spreads by
        /// `atan(2 tan(30) / size)` and is `6.782` wide where it lands, and the plane faces the ray.
        /// So the base is `0.5 log2(1/27648) + log2(6.782)`, or `-4.616`, and a 64-texel sheet adds
        /// `0.5 log2(4096)`, which is six: **1.384**.
        ///
        /// **A quad whose normals do not lean at all reads the finest level**, whatever its texture
        /// coordinates are: a sheet coordinate that stands still across a triangle has nothing to
        /// average, and `TEXTURE_FINEST_BASE` is what `coneBaseOf` answers for an area of nought.
        ///
        /// The surface is black, so what the middle pixel holds is the sheet and nothing else.
        TEST_F(RtxVisibilityTest, anEnvironmentSheetIsReadAtTheLevelItsOwnCurvatureAsksFor)
        {
            SceneIdentities identities;
            // Odd, so the middle pixel's own centre is on the axis. Small, because one pixel is
            // read and a trace is the cost of this test.
            constexpr std::uint32_t size = 17;
            constexpr std::size_t centre = centreValueOf(size);

            // Smaller than the frame at this distance, which is what puts the level inside the
            // ladder rather than under its finest.
            constexpr float half = 16.0f;
            constexpr float away = 100.0f;

            const std::array quad = uprightQuadAt(half, 0.0f);

            const auto fannedBy = [](float k) {
                return std::array<osg::Vec3f, 4>{
                    osg::Vec3f(-k, -1.0f, -k),
                    osg::Vec3f(k, -1.0f, -k),
                    osg::Vec3f(k, -1.0f, k),
                    osg::Vec3f(-k, -1.0f, k),
                };
            };

            TestTexture ladder;
            paintMipLadder(ladder);

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -away, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto levelOf = [&](std::span<const osg::Vec3f> normals) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{
                        .mPositions = quad, .mNormals = normals, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const TextureIndex environment = scene.textures().add(VFS::Path::NormalizedView("ladder.dds"));

                // Black, so the sheet is the whole of what the pixel holds: the albedo multiplies
                // everything a surface gathers and the sheet is added past it.
                const MaterialIndex material
                    = scene.addMaterial(Material{ .mEnvironment = environment, .mDiffuseColour = osg::Vec3f() });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                // The quad covers the middle of the frame and not the whole of it, which is what
                // puts the level inside the ladder: five pixels across, of seventeen.
                const Frame frame = shoot(scene, std::span(&ladder.mData, 1), camera, size);
                EXPECT_EQ(frame.mHits, 25u);

                return ladderLevel(frame.at(centre) / shownWhite());
            };

            const std::array<osg::Vec3f, 4> flat = fannedBy(0.0f);
            const std::array<osg::Vec3f, 4> leaning = fannedBy(0.2f);
            const std::array<osg::Vec3f, 4> leaningMore = fannedBy(2.0f / std::sqrt(19.0f));

            EXPECT_NEAR(levelOf(flat), 0.0f, 0.01f) << "a sheet that does not move reads the finest level";

            const float little = levelOf(leaning);
            const float much = levelOf(leaningMore);

            EXPECT_NEAR(much - little, 1.0f, 0.02f) << "four times the span is one level coarser";
            EXPECT_NEAR(little, 1.384f, 0.02f) << "and the level itself is the area the form gives";

            // Against neither end of the ladder, or the two above are a clamp rather than the form.
            EXPECT_GT(little, 0.2f);
            EXPECT_LT(much, 5.5f);
        }

        /// **At an anisotropy of one, a surface is read at the level of its footprint's long axis**,
        /// and the long axis is the cone over the facing, carried onto the texture by that axis's
        /// own scale.
        ///
        /// A quad 64 units across under a 64-texel ladder that glows, a texel a unit, tilted about
        /// the axis across the view. The cone spreads by `atan(2 tan(30) / size)` and is `6.782` wide
        /// where it meets the middle pixel, so head on the level is `log2(6.782) = 2.762`. Tilted to a facing
        /// of a half and of a quarter, the footprint stretches along the tilt by two and by four, and
        /// the level climbs by one and by two; across the tilt it does not stretch at all.
        ///
        /// **A texture twice as dense along one axis is read at that axis's scale**: head on and
        /// with `u` doubled, the footprint covers twice the texels along `u` and as many along `v`,
        /// so one level coarser. A level off the area — the mean of the two scales, which is what an
        /// isotropic cone stated before the footprint had axes — would be half a level coarser.
        TEST_F(RtxVisibilityTest, aFootprintAtAnAnisotropyOfOneIsReadAtItsLongAxis)
        {
            SceneIdentities identities;
            // Odd, so the middle pixel's own centre is on the axis.
            constexpr std::uint32_t size = 17;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr float half = 32.0f;
            constexpr float away = 100.0f;

            TestTexture ladder;
            paintMipLadder(ladder);

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -away, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto levelOf = [&](float facing, float uScale) {
                const float sine = std::sqrt(1.0f - facing * facing);
                std::array<osg::Vec3f, 4> quad = uprightQuadAt(half, 0.0f);
                for (osg::Vec3f& corner : quad)
                    corner = osg::Vec3f(corner.x(), corner.z() * sine, corner.z() * facing);
                std::array<osg::Vec2f, 4> uv = sQuadUv;
                for (osg::Vec2f& at : uv)
                    at.x() *= uScale;

                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = quad, .mTexCoords = uv, .mIndices = sQuadIndices });
                // Black, so the glow is the whole of what the pixel holds.
                const MaterialIndex material = scene.addMaterial(
                    Material{ .mEmissive = scene.textures().add(VFS::Path::NormalizedView("ladder.dds")),
                        .mDiffuseColour = osg::Vec3f() });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame = shoot(scene, std::span(&ladder.mData, 1), camera, size);
                return ladderLevel(frame.at(centre) / shownWhite());
            };

            const float headOn = std::log2(camera.mEyes.mWorld.mSpreadAngle * away);
            EXPECT_NEAR(headOn, 2.762f, 0.001f) << "the cone the form above names";

            EXPECT_NEAR(levelOf(1.0f, 1.0f), headOn, 0.02f) << "head on, the cone's own width";
            EXPECT_NEAR(levelOf(0.5f, 1.0f), headOn + 1.0f, 0.02f) << "at a facing of a half, twice it";
            EXPECT_NEAR(levelOf(0.25f, 1.0f), headOn + 2.0f, 0.02f) << "at a quarter, four times";
            EXPECT_NEAR(levelOf(1.0f, 2.0f), headOn + 1.0f, 0.02f) << "and at the denser axis's scale, not the mean";
        }

        /// The dark map multiplies the albedo, read at the unit the content bound it at and on the
        /// set of texture coordinates that unit reads.
        ///
        /// **The same numbers as the tint test, arrived at by a texture.** A dark texel of
        /// `(128, 255, 64)` over the linear-128 grey is `(0.25, 0.5, 0.125)` in linear light, which
        /// the display curve encodes to `(137, 188, 99)` — the tint test's own bytes, since a tint
        /// of `(0.5, 1, 0.25)` is the same multiply. On the second set every vertex sits on the
        /// sheet's red quadrant, so a dark map bound at a unit that reads the second set darkens
        /// the wall to red; bound at unit nought it reads the first set, which spans the sheet,
        /// and the centre pixel reads the bilinear middle of all four quadrants.
        TEST_F(RtxVisibilityTest, theDarkMapMultipliesTheAlbedoOnTheSetItsUnitReads)
        {
            SceneIdentities identities;
            // Odd for the reason the sheet test gives: the centre pixel reads the sheet's exact
            // middle.
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            const TextureData grey = describeTexel(sGreyTexel, TextureIndex(0));
            constexpr std::array<std::uint8_t, 4> sDarkTexel{ 128, 255, 64, 255 };
            const TextureData dark = describeTexel(sDarkTexel, TextureIndex(1));
            TestTexture sheet;
            paintFlat(sheet, 2, sQuadrants, "sheet");
            sheet.mData.mSlot = TextureIndex(2);
            const std::array<TextureData, 3> textures{ grey, dark, sheet.mData };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const std::array<osg::Vec2f, 4> onRed{ osg::Vec2f(0.25f, 0.25f), osg::Vec2f(0.25f, 0.25f),
                osg::Vec2f(0.25f, 0.25f), osg::Vec2f(0.25f, 0.25f) };

            const auto albedoUnder = [&](TextureIndex darkSlot, std::uint8_t unit, std::uint32_t unitStreams,
                                         const osg::Vec4f& diffuseTransform = osg::Vec4f(1.0f, 1.0f, 0.0f, 0.0f)) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{
                        .mPositions = sWallQuad,
                        .mTexCoords = sQuadUv,
                        .mExtraTexCoords = onRed,
                        .mUnitSets = unitStreams,
                        .mIndices = sQuadIndices,
                    });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds"));
                const TextureIndex darkFlat = scene.textures().add(VFS::Path::NormalizedView("dark.dds"));
                const TextureIndex darkSheet = scene.textures().add(VFS::Path::NormalizedView("sheet.dds"));
                EXPECT_EQ(darkFlat, TextureIndex(1));
                EXPECT_EQ(darkSheet, TextureIndex(2));
                Material dimmed{
                    .mDiffuse = diffuse,
                    .mDark = darkSlot,
                    .mDarkUnit = unit,
                };
                dimmed.mUnitTransforms[0] = diffuseTransform;
                const MaterialIndex material = scene.addMaterial(dimmed);
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame = shoot(scene, textures, camera, size, Shot{ .mShow = SurfaceView::Albedo });
                EXPECT_EQ(frame.mHits, size * size);
                return std::array<std::int32_t, 3>{ frame.byte(centre), frame.byte(centre + 1),
                    frame.byte(centre + 2) };
            };

            EXPECT_EQ(albedoUnder(sNoRow, 0, 0), (std::array<std::int32_t, 3>{ 188, 188, 188 }));
            EXPECT_EQ(albedoUnder(TextureIndex(1), 1, 0), (std::array<std::int32_t, 3>{ 137, 188, 99 }));

            // The sheet on the first set: the centre pixel reads the middle of it, a half in every
            // channel, which halves the grey to the tint test's 137.
            EXPECT_EQ(albedoUnder(TextureIndex(2), 0, 0), (std::array<std::int32_t, 3>{ 137, 137, 137 }));

            // The sheet on the second set, at a unit that reads it: red everywhere.
            EXPECT_EQ(albedoUnder(TextureIndex(2), 1, 1u << 2), (std::array<std::int32_t, 3>{ 188, 0, 0 }));

            // And at a unit the mesh says reads the first set, the second set is not read.
            EXPECT_EQ(albedoUnder(TextureIndex(2), 1, 0), (std::array<std::int32_t, 3>{ 137, 137, 137 }));

            // **A dark map's unit apart from the diffuse's reads its own point**, with no maps' row to say so: the
            // diffuse moved a quarter back each way would read the red quadrant's middle, and the dark map, unmoved,
            // reads the middle of the sheet still.
            const osg::Vec4f quarterBack(1.0f, 1.0f, -0.25f, -0.25f);
            EXPECT_EQ(albedoUnder(TextureIndex(2), 1, 0, quarterBack), (std::array<std::int32_t, 3>{ 137, 137, 137 }));
            EXPECT_EQ(albedoUnder(TextureIndex(2), 0, 0, quarterBack), (std::array<std::int32_t, 3>{ 188, 0, 0 }))
                << "at the diffuse's own unit, at its point";

            // **A glow map reads the set its own unit reads too**, as the draugrs' eyes do. With no
            // light, what the wall shows is its glow alone, `shownWhite` times the texel:
            // the red quadrant whole on the second set, and the middle of all four on the first.
            Shaders::VisibilityConstants unlit = camera;
            unlit.mSkyHorizon = osg::Vec3f();
            unlit.mSkyZenith = osg::Vec3f();
            unlit.mAmbient = osg::Vec3f();
            unlit.mSun.mIrradiance = osg::Vec3f();
            const auto glowUnder = [&](std::uint8_t unit, std::uint32_t unitStreams) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{
                        .mPositions = sWallQuad,
                        .mTexCoords = sQuadUv,
                        .mExtraTexCoords = onRed,
                        .mUnitSets = unitStreams,
                        .mIndices = sQuadIndices,
                    });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds"));
                scene.textures().add(VFS::Path::NormalizedView("dark.dds"));
                const TextureIndex glow = scene.textures().add(VFS::Path::NormalizedView("sheet.dds"));
                const MaterialIndex material
                    = scene.addMaterial(Material{ .mDiffuse = diffuse, .mEmissive = glow, .mEmissiveUnit = unit });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame = shoot(scene, textures, unlit, size);
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2));
            };

            const osg::Vec3f onSecond = glowUnder(1, 1u << 2);
            EXPECT_EQ(onSecond, osg::Vec3f(shownWhite(), 0.0f, 0.0f)) << "the glow read the first set";

            // The sampler weighs the four texels in fixed point, which moves the middle by parts in a
            // hundred thousand.
            const osg::Vec3f onFirst = glowUnder(1, 0);
            const float middle = 0.5f * shownWhite();
            for (std::int32_t channel = 0; channel < 3; ++channel)
                EXPECT_NEAR(onFirst[channel], middle, 1e-4f * middle) << "channel " << channel;
        }

        /// The detail and the decal maps are laid into the albedo past the dark map, in `objects.frag`'s order, each on
        /// the set of texture coordinates its own unit reads.
        ///
        /// **Over the linear-128 grey, `g = 128/255`.** A detail texel multiplies it by twice the map in display
        /// encoding, which decoded is the texel over `DETAIL_GREY`: `(32, 64, 96)` makes it `g * (0.12549, 0.25098,
        /// 0.37647) / 0.21404`, `(0.29429, 0.58859, 0.88288)`. A decal of `(255, 0, 0)` at alpha 128 is then laid
        /// over that by its alpha, `mix(detailed, red * tint, 128/255)`, tinted as the albedo is, so under a tint of
        /// `(1, 0.5, 0.25)` the detailed grey is tinted too and the red stays red. Bound at a unit that reads the
        /// second set, the decal is the quadrant sheet's red whole, alpha one, which is all there is to see.
        TEST_F(RtxVisibilityTest, theDetailAndTheDecalMapsAreLaidIntoTheAlbedoOnTheSetsTheirUnitsRead)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            constexpr std::array<std::uint8_t, 4> sDetailTexel{ 32, 64, 96, 255 };
            constexpr std::array<std::uint8_t, 4> sDecalTexel{ 255, 0, 0, 128 };
            TestTexture sheet;
            paintFlat(sheet, 2, sQuadrants, "sheet");
            sheet.mData.mSlot = TextureIndex(3);
            const std::array<TextureData, 4> textures{ describeTexel(sGreyTexel, TextureIndex(0)),
                describeTexel(sDetailTexel, TextureIndex(1)), describeTexel(sDecalTexel, TextureIndex(2)),
                sheet.mData };

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            const std::array<osg::Vec2f, 4> onRed{ osg::Vec2f(0.25f, 0.25f), osg::Vec2f(0.25f, 0.25f),
                osg::Vec2f(0.25f, 0.25f), osg::Vec2f(0.25f, 0.25f) };

            // Two sets past the first, set after set: the green quadrant's middle, then the red's.
            const std::array<osg::Vec2f, 8> onGreenThenRed{ osg::Vec2f(0.75f, 0.25f), osg::Vec2f(0.75f, 0.25f),
                osg::Vec2f(0.75f, 0.25f), osg::Vec2f(0.75f, 0.25f), osg::Vec2f(0.25f, 0.25f), osg::Vec2f(0.25f, 0.25f),
                osg::Vec2f(0.25f, 0.25f), osg::Vec2f(0.25f, 0.25f) };

            const osg::Vec4f identity(1.0f, 1.0f, 0.0f, 0.0f);
            struct Laid
            {
                TextureIndex mDetail = sNoRow;
                TextureIndex mDecal = sNoRow;
                std::uint8_t mDecalUnit = 0;
                std::uint32_t mUnitSets = 0;
                osg::Vec3f mTint{ 1.0f, 1.0f, 1.0f };
                std::span<const osg::Vec2f> mExtra = {};
                osg::Vec4f mDiffuseTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
                osg::Vec4f mDecalTransform{ 1.0f, 1.0f, 0.0f, 0.0f };
            };
            const auto albedoUnder = [&](const Laid& laid) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{
                        .mPositions = sWallQuad,
                        .mTexCoords = sQuadUv,
                        .mExtraTexCoords = laid.mExtra.empty() ? std::span<const osg::Vec2f>(onRed) : laid.mExtra,
                        .mUnitSets = laid.mUnitSets,
                        .mIndices = sQuadIndices,
                    });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds"));
                EXPECT_EQ(scene.textures().add(VFS::Path::NormalizedView("detail.dds")), TextureIndex(1));
                EXPECT_EQ(scene.textures().add(VFS::Path::NormalizedView("decal.dds")), TextureIndex(2));
                EXPECT_EQ(scene.textures().add(VFS::Path::NormalizedView("sheet.dds")), TextureIndex(3));
                Material worn{
                    .mDiffuse = diffuse,
                    .mDetail = laid.mDetail,
                    .mDecal = laid.mDecal,
                    .mDecalUnit = laid.mDecalUnit,
                    .mDiffuseColour = laid.mTint,
                };
                worn.mUnitTransforms[0] = laid.mDiffuseTransform;
                if (laid.mDecalUnit != 0)
                    worn.mUnitTransforms[laid.mDecalUnit] = laid.mDecalTransform;
                const MaterialIndex material = scene.addMaterial(worn);
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame = shoot(scene, textures, camera, size, Shot{ .mShow = SurfaceView::Albedo });
                EXPECT_EQ(frame.mHits, size * size);
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2));
            };
            const auto expectNear = [](const osg::Vec3f& got, const osg::Vec3f& wanted, float tolerance) {
                for (std::int32_t channel = 0; channel < 3; ++channel)
                    EXPECT_NEAR(got[channel], wanted[channel], tolerance) << "channel " << channel;
            };

            const float grey = 128.0f / 255.0f;
            const osg::Vec3f detailed = osg::Vec3f(32.0f, 64.0f, 96.0f) * (grey / 255.0f / Shaders::DETAIL_GREY);
            expectNear(albedoUnder({}), osg::Vec3f(grey, grey, grey), 1e-6f);
            expectNear(albedoUnder({ .mDetail = TextureIndex(1) }), detailed, 1e-5f);
            expectNear(detailed, osg::Vec3f(0.29429f, 0.58859f, 0.88288f), 1e-5f);

            const float alpha = 128.0f / 255.0f;
            const osg::Vec3f red(1.0f, 0.0f, 0.0f);
            expectNear(albedoUnder({ .mDetail = TextureIndex(1), .mDecal = TextureIndex(2) }),
                detailed * (1.0f - alpha) + red * alpha, 1e-5f);

            const osg::Vec3f tint(1.0f, 0.5f, 0.25f);
            expectNear(albedoUnder({ .mDetail = TextureIndex(1), .mDecal = TextureIndex(2), .mTint = tint }),
                osg::componentMultiply(detailed, tint) * (1.0f - alpha) + red * alpha, 1e-5f);

            // On the second set, at a unit that reads it: the red quadrant, alpha one, laid whole.
            expectNear(albedoUnder({ .mDecal = TextureIndex(3), .mDecalUnit = 1, .mUnitSets = 1u << 2 }), red, 1e-6f);

            // At a unit the mesh says reads the first set, the middle of the sheet: a half in every channel, alpha
            // one. The sampler weighs the four texels in fixed point, which moves the middle by parts in a hundred
            // thousand.
            expectNear(
                albedoUnder({ .mDecal = TextureIndex(3), .mDecalUnit = 1 }), osg::Vec3f(0.5f, 0.5f, 0.5f), 1e-4f);

            // **Each unit reads the set its two bits name**, the third set as well as the second: green on the first
            // set past the first, red on the second.
            const osg::Vec3f green(0.0f, 1.0f, 0.0f);
            expectNear(
                albedoUnder(
                    { .mDecal = TextureIndex(3), .mDecalUnit = 2, .mUnitSets = 1u << 4, .mExtra = onGreenThenRed }),
                green, 1e-6f);
            expectNear(
                albedoUnder(
                    { .mDecal = TextureIndex(3), .mDecalUnit = 2, .mUnitSets = 2u << 4, .mExtra = onGreenThenRed }),
                red, 1e-6f);

            // **A unit is read through its own transform and not the diffuse's**, as a replacer's window scrolls its
            // light on the base set while its frame stands on another: the diffuse's moved a half across onto green,
            // and the decal stays on red; its own moved the same way moves it onto green.
            const osg::Vec4f halfAcross(1.0f, 1.0f, 0.5f, 0.0f);
            expectNear(albedoUnder({ .mDecal = TextureIndex(3),
                           .mDecalUnit = 1,
                           .mUnitSets = 1u << 2,
                           .mDiffuseTransform = halfAcross,
                           .mDecalTransform = identity }),
                red, 1e-6f);
            expectNear(albedoUnder({ .mDecal = TextureIndex(3),
                           .mDecalUnit = 1,
                           .mUnitSets = 1u << 2,
                           .mDiffuseTransform = identity,
                           .mDecalTransform = halfAcross }),
                green, 1e-6f);

            // Both moved alike, on another set than the diffuse's: through the transform they share, onto green.
            expectNear(albedoUnder({ .mDecal = TextureIndex(3),
                           .mDecalUnit = 1,
                           .mUnitSets = 1u << 2,
                           .mDiffuseTransform = halfAcross,
                           .mDecalTransform = halfAcross }),
                green, 1e-6f);

            // And on the first set too, where it would otherwise share the diffuse's point: the middle of the sheet a
            // quarter back each way is the red quadrant's middle.
            expectNear(albedoUnder({ .mDecal = TextureIndex(3),
                           .mDecalUnit = 1,
                           .mDecalTransform = osg::Vec4f(1.0f, 1.0f, -0.25f, -0.25f) }),
                red, 1e-6f);
        }

        /// **A material's row of transforms follows its rewrites in a standing scene**: taken when a map it holds is
        /// read through a transform, rewritten when that transform moves, given back when it reads none, and taken
        /// again. A decal on the second set over the quadrant sheet shows which: untransformed the red quadrant's
        /// middle, a half across the green's, a half up the blue's.
        TEST_F(RtxVisibilityTest, aMaterialsRowOfTransformsFollowsItsRewrites)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            TestTexture sheet;
            paintFlat(sheet, 2, sQuadrants, "sheet");
            sheet.mData.mSlot = TextureIndex(1);
            const std::array<TextureData, 2> textures{ describeTexel(sGreyTexel, TextureIndex(0)), sheet.mData };
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            const std::array<osg::Vec2f, 4> onRed{ osg::Vec2f(0.25f, 0.25f), osg::Vec2f(0.25f, 0.25f),
                osg::Vec2f(0.25f, 0.25f), osg::Vec2f(0.25f, 0.25f) };

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(scene,
                MeshArrays{
                    .mPositions = sWallQuad,
                    .mTexCoords = sQuadUv,
                    .mExtraTexCoords = onRed,
                    .mUnitSets = 1u << 2,
                    .mIndices = sQuadIndices,
                });
            Material decaled{
                .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds")),
                .mDecal = scene.textures().add(VFS::Path::NormalizedView("sheet.dds")),
                .mDecalUnit = 1,
            };
            const MaterialIndex material = scene.addMaterial(decaled);
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

            const auto decalUnder = [&](const osg::Vec4f& transform, const bool standing) {
                decaled.mUnitTransforms[1] = transform;
                scene.setMaterial(material, decaled);
                const Frame frame = shoot(
                    scene, textures, camera, size, Shot{ .mShow = SurfaceView::Albedo, .mSetScene = !standing });
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2));
            };
            const osg::Vec4f identity(1.0f, 1.0f, 0.0f, 0.0f);
            const osg::Vec4f halfAcross(1.0f, 1.0f, 0.5f, 0.0f);
            const osg::Vec4f halfUp(1.0f, 1.0f, 0.0f, 0.5f);
            const osg::Vec3f red(1.0f, 0.0f, 0.0f);
            const osg::Vec3f green(0.0f, 1.0f, 0.0f);
            const osg::Vec3f blue(0.0f, 0.0f, 1.0f);

            EXPECT_EQ(decalUnder(halfAcross, false), green) << "the row taken";
            EXPECT_EQ(decalUnder(halfUp, true), blue) << "the row rewritten";
            EXPECT_EQ(decalUnder(identity, true), red) << "the row given back";
            EXPECT_EQ(decalUnder(halfAcross, true), green) << "a row taken again";
        }

        /// A bump map moves where the environment sheet is read and dims it, and a gloss map scales it, as
        /// `objects.frag` reads both beside an environment map.
        ///
        /// **At the centre pixel the eye's reflection lands on the middle of the quadrant sheet** (the sheet test),
        /// `(0.5, 0.5, 0.5)`, added as `shownWhite * 0.5 * tint`. A bump texel of red one and green nought moves
        /// that by the matrix's first column, `(m00, m10)`, as `rg * bumpMapMatrix` reads an `osg::Matrix2` handed
        /// over unchanged: `(0, 0.25)` lands on `v = 0.75`, the sheet's second row, half blue and half white,
        /// `(0.5, 0.5, 1)`. Its blue of one dims the sheet by `clamp(1 * -0.5 + 1)`, a half in display encoding,
        /// which is `DETAIL_GREY` decoded. A gloss texel of `(255, 128, 0)` multiplies what is read by itself.
        TEST_F(RtxVisibilityTest, aBumpMapMovesAndDimsTheSheetAndAGlossMapScalesIt)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);

            constexpr std::array<std::uint8_t, 4> sBumpTexel{ 255, 0, 255, 255 };
            constexpr std::array<std::uint8_t, 4> sGlossTexel{ 255, 128, 0, 255 };
            TestTexture sheet;
            paintFlat(sheet, 2, sQuadrants, "sheet");
            sheet.mData.mSlot = TextureIndex(1);
            const std::array<TextureData, 4> textures{ describeTexel(sGreyTexel, TextureIndex(0)), sheet.mData,
                describeTexel(sBumpTexel, TextureIndex(2)), describeTexel(sGlossTexel, TextureIndex(3)) };

            const osg::Vec3f tint(1.0f, 0.5f, 0.25f);
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            struct Sheeted
            {
                bool mSheet = true;
                TextureIndex mBump = sNoRow;
                osg::Vec4f mBumpMatrix{ 0.0f, 0.0f, 0.25f, 0.0f };
                osg::Vec2f mBumpLuma{ -0.5f, 1.0f };
                TextureIndex mGloss = sNoRow;
            };
            const auto radianceUnder = [&](const Sheeted& sheeted) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds"));
                const TextureIndex environment = scene.textures().add(VFS::Path::NormalizedView("sheet.dds"));
                EXPECT_EQ(scene.textures().add(VFS::Path::NormalizedView("bump.dds")), TextureIndex(2));
                EXPECT_EQ(scene.textures().add(VFS::Path::NormalizedView("gloss.dds")), TextureIndex(3));
                const MaterialIndex material = scene.addMaterial(Material{
                    .mDiffuse = diffuse,
                    .mEnvironment = sheeted.mSheet ? environment : sNoRow,
                    .mEnvironmentColour = tint,
                    .mBump = sheeted.mBump,
                    .mBumpMatrix = sheeted.mBumpMatrix,
                    .mBumpLuma = sheeted.mBumpLuma,
                    .mGloss = sheeted.mGloss,
                });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame = shoot(scene, textures, camera, size);
                EXPECT_EQ(frame.mHits, size * size);
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2));
            };

            // A wall with no sheet carries its maps through the same tuple, so what the sheet adds is the difference.
            const osg::Vec3f bare
                = radianceUnder({ .mSheet = false, .mBump = TextureIndex(2), .mGloss = TextureIndex(3) });
            const auto expectAdded = [&](const Sheeted& sheeted, const osg::Vec3f& read, const char* what) {
                const osg::Vec3f added = radianceUnder(sheeted) - bare;
                for (std::int32_t channel = 0; channel < 3; ++channel)
                {
                    const float wanted = shownWhite() * read[channel] * tint[channel];
                    EXPECT_NEAR(added[channel], wanted, 1e-4f * shownWhite()) << what << ", channel " << channel;
                }
            };

            const osg::Vec3f middle(0.5f, 0.5f, 0.5f);
            const osg::Vec3f secondRow(0.5f, 0.5f, 1.0f);
            const osg::Vec3f gloss(1.0f, 128.0f / 255.0f, 0.0f);
            expectAdded({}, middle, "no maps");
            expectAdded({ .mBump = TextureIndex(2) }, secondRow * Shaders::DETAIL_GREY, "bumped");
            expectAdded({ .mGloss = TextureIndex(3) }, osg::componentMultiply(middle, gloss), "glossed");
            expectAdded({ .mBump = TextureIndex(2), .mGloss = TextureIndex(3) },
                osg::componentMultiply(secondRow, gloss) * Shaders::DETAIL_GREY, "bumped and glossed");

            // The matrix's other column moves nothing a red-only texel reads, and the luma's bias alone sets the dim.
            expectAdded({ .mBump = TextureIndex(2),
                            .mBumpMatrix = osg::Vec4f(0.0f, 0.25f, 0.0f, 0.25f),
                            .mBumpLuma = { 0.0f, 0.5f } },
                middle * Shaders::DETAIL_GREY, "the second column");
        }

        /// **A texture is read past its edge as its file wraps it**: through the sampler the slot's wrap
        /// names, which its texel word carries (`TEXTURE_WRAP_SHIFT`).
        ///
        /// Every corner of the wall at `(1.25, 1.25)` on the quadrant sheet, two texels a side, so the
        /// read is one point at level nought. Repeated, the point is `(0.25, 0.25)`, the red texel's
        /// centre; clamped along `s`, it stops at the right column's centre and repeats along `t`, the
        /// green texel; clamped along `t` alone, the blue one; clamped along both, the white one. What
        /// the eye sees glows, black under it, so the pixel holds the texel times `shownWhite`.
        TEST_F(RtxVisibilityTest, aTextureIsReadPastItsEdgeAsItsFileWrapsIt)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 9;
            constexpr std::size_t centre = centreValueOf(size);
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto glowWrapped = [&](TextureWrap wrap) {
                TestTexture sheet;
                paintFlat(sheet, 2, sQuadrants, "sheet");
                sheet.mData.mWrap = wrap;

                const std::array<osg::Vec2f, 4> pastTheEdge{ osg::Vec2f(1.25f, 1.25f), osg::Vec2f(1.25f, 1.25f),
                    osg::Vec2f(1.25f, 1.25f), osg::Vec2f(1.25f, 1.25f) };
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = pastTheEdge, .mIndices = sQuadIndices });
                const MaterialIndex material = scene.addMaterial(
                    Material{ .mEmissive = scene.textures().add(VFS::Path::NormalizedView("sheet.dds"), wrap),
                        .mDiffuseColour = osg::Vec3f() });
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

                const Frame frame = shoot(scene, std::span(&sheet.mData, 1), camera, size);
                EXPECT_EQ(frame.mHits, size * size);
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2)) / shownWhite();
            };

            EXPECT_EQ(glowWrapped(TextureWrap::Repeat), osg::Vec3f(1.0f, 0.0f, 0.0f));
            EXPECT_EQ(glowWrapped(TextureWrap::ClampS), osg::Vec3f(0.0f, 1.0f, 0.0f));
            EXPECT_EQ(glowWrapped(TextureWrap::ClampT), osg::Vec3f(0.0f, 0.0f, 1.0f));
            EXPECT_EQ(glowWrapped(TextureWrap::Clamp), osg::Vec3f(1.0f, 1.0f, 1.0f));
        }

        /// A surface that adds is met by no ray that shades, adds at the picture's own extent, and
        /// adds by its own alpha.
        ///
        /// **Three questions of one scene.** The trace's own frame must not change when an additive
        /// quad is held in front of the wall — no shading ray meets it, so the wall behind is lit
        /// and hit exactly as before — the shown picture must be brighter where the quad is and
        /// unchanged where it is not, because the composite gathered it there and nowhere else, and
        /// what it adds must be the material's own alpha times what the texture paints.
        ///
        /// **The alpha is the third question because it is the one a predicate can lose.** A device
        /// material stores the surface's own alpha only where the content asked a blend to read one
        /// — `Material::isBlended` — and asking the narrower `isTranslucent` instead sends every
        /// additive surface over at one, which is a sheet drawn at full strength however far its
        /// controller has faded it.
        TEST_F(RtxVisibilityTest, anAdditiveSurfaceAddsByItsOwnAlphaAndIsMetByNothingThatShades)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            constexpr std::array<std::uint8_t, 4> sGreenTexel{ 0, 255, 0, 255 };
            const std::array<TextureData, 3> textures{ describeTexel(sGreyTexel, TextureIndex(0)),
                describeTexel(sRedTexel, TextureIndex(1)), describeTexel(sGreenTexel, TextureIndex(2)) };

            const Shaders::VisibilityConstants camera = wallCamera(
                size, osg::Vec3f(2.0f, 2.0f, 2.0f), osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f));

            // A quad forty units across held halfway to the wall, which the centre pixel looks
            // through and a corner pixel does not.
            const std::array<osg::Vec3f, 4> held = uprightQuadAt(20.0f, -50.0f);

            const auto build = [&](std::optional<float> alpha, InstanceClass sheetClass = InstanceClass::Static,
                                   bool decaled = false) {
                SceneDesc scene(identities);
                const MeshIndex wall = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds"));
                const TextureIndex glow = scene.textures().add(VFS::Path::NormalizedView("red.dds"));
                const TextureIndex decal = scene.textures().add(VFS::Path::NormalizedView("green.dds"));
                scene.addInstance(
                    MeshInstance{ .mMesh = wall, .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse }) });

                if (alpha.has_value())
                {
                    const MeshIndex sheet = Testing::addMesh(
                        scene, MeshArrays{ .mPositions = held, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                    const MaterialIndex additive = scene.addMaterial(Material{
                        .mDiffuse = glow,
                        .mDecal = decaled ? decal : sNoRow,
                        .mOpacity = *alpha,
                        .mAlphaMode = AlphaMode::Blend,
                        .mBlend = BlendKind::Add,
                    });
                    scene.addInstance(MeshInstance{ .mMesh = sheet, .mMaterial = additive, .mClass = sheetClass });
                }

                return scene;
            };

            // The trace's own surface and bounce, read before the composite that gathers what adds:
            // a quad the eye met would stand at fifty where the wall stands at a hundred.
            std::vector<float> withSurface;
            std::vector<float> withoutSurface;
            std::vector<float> withBounce;
            std::vector<float> withoutBounce;
            std::vector<std::uint8_t> withShown;
            std::vector<std::uint8_t> withoutShown;

            const Frame with = shoot(build(0.5f), textures, camera, size);
            EXPECT_EQ(with.mHits, size * size);
            mProbe.readChannel(Channel::Surface, withSurface);
            mProbe.readChannel(Channel::Indirect, withBounce);
            mRenderer.readPixels(withShown);

            const Frame without = shoot(build(std::nullopt), textures, camera, size);
            EXPECT_EQ(without.mHits, size * size);
            mProbe.readChannel(Channel::Surface, withoutSurface);
            mProbe.readChannel(Channel::Indirect, withoutBounce);
            mRenderer.readPixels(withoutShown);

            requireFrame(withShown, size);
            requireFrame(withoutShown, size);

            // The depth channel is two values a pixel: the clip depth, and the distance the ray
            // travelled.
            ASSERT_EQ(withSurface.size(), std::size_t{ size } * size * 2);
            EXPECT_NEAR(withSurface[centreOf(size) * 2 + 1], 100.0f, 0.1f) << "the eye met the additive quad";
            EXPECT_EQ(withSurface, withoutSurface);
            EXPECT_EQ(withBounce, withoutBounce) << "a bounce met the additive quad";

            EXPECT_GT(std::int32_t{ withShown[centre] }, std::int32_t{ withoutShown[centre] })
                << "the quad added nothing red";

            // The other channels in radiance and not in the picture: the tone pass grades a colour
            // by its luminance (`contrastScale`, `saturatedChannel`), so the red the quad adds
            // moves the shown green and blue by a step wherever the grade's rounding falls.
            EXPECT_EQ(with.at(centre + 1), without.at(centre + 1)) << "the quad added green";
            EXPECT_EQ(with.at(centre + 2), without.at(centre + 2)) << "the quad added blue";

            const std::size_t corner = 4;
            EXPECT_EQ(withShown[corner], withoutShown[corner]) << "the quad reached a pixel it does not cover";
            EXPECT_EQ(withShown[corner + 1], withoutShown[corner + 1]);

            // **What it adds, measured as radiance rather than as the picture.** The composite sums
            // `texel * tint * alpha` over the crossings, so the added red is the material's own
            // alpha times a constant this scene never changes — half the alpha adds half the red,
            // and no alpha adds nothing at all.
            const auto addedRedAt = [&](std::optional<float> alpha) {
                const Frame frame = shoot(build(alpha), textures, camera, size);
                EXPECT_EQ(frame.mHits, size * size);

                return frame.at(centre);
            };

            const float bare = addedRedAt(std::nullopt);
            const float quarter = addedRedAt(0.25f) - bare;
            const float half = addedRedAt(0.5f) - bare;

            EXPECT_GT(quarter, 0.0f) << "a quarter of the sheet is some of it";
            EXPECT_NEAR(half, 2.0f * quarter, 1.0e-3f) << "and twice as much alpha adds twice as much";
            EXPECT_NEAR(addedRedAt(0.0f), bare, 1.0e-4f) << "a sheet faded to nothing adds nothing";

            // **A decal is laid into what a crossing paints as into what a surface shows** (`crossingOf`): green at
            // alpha one over the red sheet, laid by the sheet's own alpha of a half as well, so the texel is half red
            // and half green, and at that alpha each adds half what the red sheet alone added.
            const Frame bareFrame = shoot(build(std::nullopt), textures, camera, size);
            const Frame decaled = shoot(build(0.5f, InstanceClass::Static, true), textures, camera, size);
            EXPECT_NEAR(decaled.at(centre) - bareFrame.at(centre), 0.5f * half, 1.0e-3f) << "the decal's red";
            EXPECT_NEAR(decaled.at(centre + 1) - bareFrame.at(centre + 1), 0.5f * half, 1.0e-3f) << "the decal's green";

            // **A camera that does not draw the sheet's class adds nothing of it**, as a map tile
            // draws no effect: the same sheet as an effect's, under a camera of the statics alone,
            // and under one that draws effects too.
            Shaders::VisibilityConstants statics = camera;
            statics.mRayMask = classBit(InstanceClass::Static);
            const Frame left = shoot(build(0.5f, InstanceClass::Effect), textures, statics, size);
            const Frame none = shoot(build(std::nullopt), textures, statics, size);
            EXPECT_EQ(left.at(centre), none.at(centre)) << "an effect the camera leaves out added its red";

            Shaders::VisibilityConstants effects = statics;
            effects.mRayMask |= classBit(InstanceClass::Effect);
            EXPECT_GT(shoot(build(0.5f, InstanceClass::Effect), textures, effects, size).at(centre), none.at(centre))
                << "and one it draws added none";

            // **A sheet wears its dark map and its sphere-mapped sheet**, as `objects.frag` draws a
            // shield spell's: the grey texel under a red dark map adds red alone, and a red sheet
            // adds `shownWhite` times its alpha past the lit grey, with no light in it.
            const auto sheetAdds = [&](const Material& worn) {
                SceneDesc scene = build(std::nullopt);
                const MeshIndex sheet = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = held, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                scene.addInstance(MeshInstance{ .mMesh = sheet, .mMaterial = scene.addMaterial(worn) });
                const Frame frame = shoot(scene, textures, camera, size);
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2));
            };
            const Material greySheet{
                .mDiffuse = TextureIndex(0), .mOpacity = 0.5f, .mAlphaMode = AlphaMode::Blend, .mBlend = BlendKind::Add
            };
            Material darkened = greySheet;
            darkened.mDark = TextureIndex(1);
            Material sheeted = greySheet;
            sheeted.mEnvironment = TextureIndex(1);

            const Frame alone = shoot(build(std::nullopt), textures, camera, size);
            const osg::Vec3f wall(alone.at(centre), alone.at(centre + 1), alone.at(centre + 2));
            const osg::Vec3f plain = sheetAdds(greySheet);
            const osg::Vec3f dark = sheetAdds(darkened);
            ASSERT_GT(plain.y(), wall.y()) << "a grey sheet adds green";
            EXPECT_GT(dark.x(), wall.x()) << "the dark map took the red";
            EXPECT_EQ(dark.y(), wall.y()) << "the dark map was not read";

            const osg::Vec3f withSheet = sheetAdds(sheeted);
            EXPECT_NEAR(withSheet.x() - plain.x(), 0.5f * shownWhite(), 1e-5f) << "the sheet was not added";
            EXPECT_EQ(withSheet.y(), plain.y()) << "and nothing but its red";

            // **And its bump and gloss maps, as a surface's sheet wears them** (`sheetMapsAt`): a green gloss map
            // takes all of the red sheet, and a bump map's luma of a half in display encoding, `DETAIL_GREY` decoded,
            // dims it to that. The sheet is one texel, so where the bump map moves it reads the same red.
            Material glossed = sheeted;
            glossed.mGloss = TextureIndex(2);
            EXPECT_NEAR(sheetAdds(glossed).x(), plain.x(), 1e-5f) << "the gloss map left red";
            Material bumped = sheeted;
            bumped.mBump = TextureIndex(0);
            bumped.mBumpLuma = osg::Vec2f(0.0f, 0.5f);
            EXPECT_NEAR(sheetAdds(bumped).x() - plain.x(), 0.5f * shownWhite() * Shaders::DETAIL_GREY, 1e-5f)
                << "the bump map's luma did not dim the sheet";

            // **Each sheet glows by its own texture**, as the rasterizer sums `texel * alpha * (light +
            // glow)` per crossing: a red sheet that glows white, laid on a grey one that does not,
            // adds what each adds alone. Laid on one plane, so both stand where the one light is
            // read. The red texel has no green, so the pair adds the grey sheet's green and no more;
            // a mean glow over both spread `0.25 * shownWhite` of green onto the grey.
            const auto pairAdds = [&](const std::vector<Material>& worn) {
                SceneDesc scene = build(std::nullopt);
                const MeshIndex sheet = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = held, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                for (const Material& one : worn)
                    scene.addInstance(MeshInstance{ .mMesh = sheet, .mMaterial = scene.addMaterial(one) });
                const Frame frame = shoot(scene, textures, camera, size);
                return osg::Vec3f(frame.at(centre), frame.at(centre + 1), frame.at(centre + 2)) - wall;
            };
            Material glowing = greySheet;
            glowing.mDiffuse = TextureIndex(1);
            glowing.mEmissiveColour = osg::Vec3f(1.0f, 1.0f, 1.0f);

            const osg::Vec3f redAlone = pairAdds({ glowing });
            const osg::Vec3f greyAlone = pairAdds({ greySheet });
            const osg::Vec3f both = pairAdds({ glowing, greySheet });
            ASSERT_GT(redAlone.x(), 0.5f * shownWhite() * 0.99f) << "the red sheet did not glow";
            EXPECT_NEAR(redAlone.y(), 0.0f, 1e-5f) << "a red texel glowed green";
            EXPECT_NEAR(both.y(), greyAlone.y(), 1e-4f) << "the red sheet's glow lit the grey one's texels";
            for (std::int32_t channel = 0; channel < 3; ++channel)
                EXPECT_NEAR(both[channel], redAlone[channel] + greyAlone[channel], 1e-3f * both[channel] + 1e-5f)
                    << "two sheets on one plane add other than each alone, channel " << channel;
        }

        /// **An additive sheet is drawn from the face the content draws, and not from its back.**
        /// The rasterizer draws the world with `GL_CULL_FACE` on, and what adds is drawn rather
        /// than shaded — so the walk that stands in for that pass culls what it culls.
        ///
        /// `meshes/e/magic_hit_s.nif`, the ellipsoid a Shield spell puts around an actor, is what
        /// asks: it is closed, single-sided and additive, and it encloses the eye in first person.
        /// Culling nothing, the trace added its far wall over every pixel of the frame, and the
        /// player looked out through a purple haze the rasterizer never drew.
        TEST_F(RtxVisibilityTest, anAdditiveSurfaceIsDrawnFromTheFaceTheContentDraws)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);

            const TextureData grey = describeTexel(sGreyTexel, TextureIndex(0));
            const TextureData red = describeTexel(sRedTexel, TextureIndex(1));
            const std::array<TextureData, 2> textures{ grey, red };

            const Shaders::VisibilityConstants camera = wallCamera(
                size, osg::Vec3f(2.0f, 2.0f, 2.0f), osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f));

            const std::array<osg::Vec3f, 4> held = uprightQuadAt(20.0f, -50.0f);

            const auto build = [&](std::optional<std::array<osg::Vec3f, 4>> sheet, bool twoSided) {
                SceneDesc scene(identities);
                const MeshIndex wall = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("grey.dds"));
                const TextureIndex glow = scene.textures().add(VFS::Path::NormalizedView("red.dds"));
                scene.addInstance(
                    MeshInstance{ .mMesh = wall, .mMaterial = scene.addMaterial(Material{ .mDiffuse = diffuse }) });

                if (sheet.has_value())
                {
                    const MeshIndex mesh = Testing::addMesh(
                        scene, MeshArrays{ .mPositions = *sheet, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
                    const MaterialIndex additive = scene.addMaterial(Material{
                        .mDiffuse = glow,
                        .mOpacity = 0.5f,
                        .mAlphaMode = AlphaMode::Blend,
                        .mBlend = BlendKind::Add,
                        .mTwoSided = twoSided,
                    });
                    scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = additive });
                }

                return scene;
            };

            const auto redAt = [&](std::optional<std::array<osg::Vec3f, 4>> sheet, bool twoSided) {
                const Frame frame = shoot(build(sheet, twoSided), textures, camera, size);
                EXPECT_EQ(frame.mHits, size * size);

                return frame.at(centre);
            };

            const float bare = redAt(std::nullopt, false);
            const float facing = redAt(held, false);
            const float turnedAway = redAt(turned(held), false);
            const float bothWays = redAt(turned(held), true);

            EXPECT_GT(facing, bare + 1.0e-3f) << "the face the content draws adds nothing";
            EXPECT_NEAR(turnedAway, bare, 1.0e-4f) << "the back of a single-sided sheet was drawn";
            EXPECT_NEAR(bothWays, facing, 1.0e-4f) << "a sheet drawn both ways adds from either face";
        }

        /// **The face a placement shows is the rasterizer's: clockwise XOR mirrored.**
        ///
        /// Traversal carries the ray into the mesh's own space and reads the winding there, so a
        /// placement of a negative determinant leaves the face alone, where the rasterizer, reading
        /// the winding on the screen, turns it round. `InstanceRecord::mFlipFacing` composes the two,
        /// and the eye, which culls a single-sided back, meets the quad or the wall behind it:
        ///
        /// - unmirrored and counter-clockwise, the mesh's own face: met;
        /// - mirrored and counter-clockwise, which the rasterizer culls: the wall;
        /// - unmirrored and clockwise, a content file's own `NiStencilProperty`: the wall;
        /// - mirrored and clockwise, a rigid left body part, which `SceneUtil::attach` builds under
        ///   a scale of minus one and states clockwise over: met — the case that, read the other
        ///   way, takes every left arm in the game out of the frame;
        /// - a mesh mirrored in its own vertices, wound the other way, unmirrored and clockwise, as
        ///   a skinned left part stands once its skin mirrored it: met.
        TEST_F(RtxVisibilityTest, aPlacementShowsTheFaceTheRasterizerShowsMirroredOrClockwise)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;

            const Shaders::VisibilityConstants camera = wallCamera(
                size, osg::Vec3f(2.0f, 2.0f, 2.0f), osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f));

            // A quad halfway to the wall and square about the axis, so a mirror about x leaves it
            // where it was and changes nothing but its winding.
            const std::array<osg::Vec3f, 4> held = uprightQuadAt(20.0f, -50.0f);
            const osg::Matrixf mirror = osg::Matrixf::scale(-1.0f, 1.0f, 1.0f);

            const auto metAt = [&](std::span<const osg::Vec3f, 4> quad, const osg::Matrixf& place, bool clockwise) {
                SceneDesc scene(identities);
                addQuad(scene, sWallQuad);
                scene.addInstance(MeshInstance{ .mTransform = WorldTransform(place),
                    .mMesh = addQuadMesh(scene, quad),
                    .mMaterial = addGrey(scene),
                    .mClockwise = clockwise });

                EXPECT_EQ(shoot(scene, {}, camera, size).mHits, size * size);

                std::vector<float> depth;
                mProbe.readChannel(Channel::Surface, depth);
                EXPECT_EQ(depth.size(), std::size_t{ size } * size * 2);

                return depth[centreOf(size) * 2 + 1];
            };

            EXPECT_NEAR(metAt(held, osg::Matrixf::identity(), false), 50.0f, 0.1f) << "the quad stands halfway";
            EXPECT_NEAR(metAt(held, mirror, false), 100.0f, 0.1f) << "a mirror showed the face the rasterizer culls";

            EXPECT_NEAR(metAt(held, osg::Matrixf::identity(), true), 100.0f, 0.1f)
                << "a clockwise front showed the face its winding calls the front";
            EXPECT_NEAR(metAt(held, mirror, true), 50.0f, 0.1f) << "a rigid left part lost its face";
            EXPECT_NEAR(metAt(turned(held), osg::Matrixf::identity(), true), 50.0f, 0.1f)
                << "a part its skin mirrored lost its face";
        }

        /// The mip chain a ray cone selects from, at a distance chosen so the answer is a whole
        /// number.
        ///
        /// Sixty-four texels across a quad that exactly fills a sixty-degree frame at a hundred
        /// units: one texel per pixel, so the cone is one texel wide and the level is zero. The
        /// arithmetic, which the shader repeats:
        ///
        ///   spread    = atan(2 * tan(30) / 64)  = 0.0180402 radians per pixel
        ///   coneWidth = spread * 100            = 1.80402 units
        ///   texelArea = 1 * 64 * 64             = 4096      (the shader's doubled form)
        ///   worldArea = |cross| = 115.47^2      = 13333.3   (doubled the same way, so it cancels)
        ///   lambda    = 0.5 * log2(4096/13333.3) + log2(1.80402) = -0.85138 + 0.85140 = 0
        ///
        /// Double the distance and the cone doubles, so lambda becomes exactly one. Each level is a
        /// different grey, so the level chosen is legible in a single pixel.
        TEST_F(RtxVisibilityTest, theConeReadsTheMipTheDistanceCallsFor)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;

            TestTexture ladder;
            paintMipLadder(ladder);
            const std::span<const TextureData> textures(&ladder.mData, 1);

            const std::array positions = cardAt(0.0f);

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(
                scene, MeshArrays{ .mPositions = positions, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            const MaterialIndex material
                = scene.addMaterial(Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("mip.dds")) });
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

            // The bias goes in as the request's epsilon, the way a frame's does, so the test reads
            // the whole path and not a field a test set by hand.
            const auto renderAt = [&](float distance, float levelBias) {
                Shaders::VisibilityConstants camera = Testing::makeCamera(
                    osg::Vec3f(0.0f, -distance, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f);

                const Frame frame = shoot(
                    scene, textures, camera, size, Shot{ .mLevelEpsilon = levelBias, .mShow = SurfaceView::Albedo });
                return frame.byte(centreValueOf(size));
            };

            // Within a byte, because the claim is which level was read and the levels are twenty-odd
            // bytes apart once encoded — no rounding difference between the shader's transfer
            // function and this one can make a level look like its neighbour. Exact equality would
            // fail on the third, whose encoded value happens to land on 207.51.
            EXPECT_NEAR(renderAt(100.0f, 0.0f), encodeSrgb(40.0f / 255.0f), 1);
            EXPECT_NEAR(renderAt(200.0f, 0.0f), encodeSrgb(70.0f / 255.0f), 1);

            // And the far end of the ladder, so a shader that clamped at level one would be caught.
            EXPECT_NEAR(renderAt(1600.0f, 0.0f), encodeSrgb(160.0f / 255.0f), 1);

            // **The frame's bias moves every level by the same amount**: what an upscaler's
            // shown pixel, half the traced one across, reads one level finer. Level one at two
            // hundred units reads as level nought under a bias of minus one, level four at sixteen
            // hundred as level three, and the finest level cannot go finer. Plus one reads coarser,
            // so the sign is pinned and not only the size.
            EXPECT_NEAR(renderAt(200.0f, -1.0f), encodeSrgb(40.0f / 255.0f), 1);
            EXPECT_NEAR(renderAt(1600.0f, -1.0f), encodeSrgb(130.0f / 255.0f), 1);
            EXPECT_NEAR(renderAt(100.0f, -1.0f), encodeSrgb(40.0f / 255.0f), 1) << "nothing finer than the finest";
            EXPECT_NEAR(renderAt(200.0f, 1.0f), encodeSrgb(100.0f / 255.0f), 1);
        }

        /// Ground: layers summed by their masks, at the weights the mask grid names.
        ///
        /// Two layers over one quad, each a solid colour, with a mask two weights wide: layer zero
        /// is [1, 0] and layer one [0, 1]. A mask samples at `u * width - 0.5`, so texel centres sit
        /// at u = 0.25 and u = 0.75 and the weight between them is a straight ramp — pure layer zero
        /// left of the first centre, pure layer one right of the second, and exactly half of each in
        /// the middle. Those three points are what this checks, because they are the ones the
        /// arithmetic pins: 0.5 of a linear one encodes to 1.055 * 0.5^(1/2.4) - 0.055, or 188.
        TEST_F(RtxVisibilityTest, groundSumsItsLayersByTheWeightsItsMasksName)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;

            // Two solid textures and one two-texel strip, all one level so nothing but the layer
            // arithmetic can move a byte.
            const auto makeSolid = [](std::uint8_t red, std::uint8_t green, std::uint8_t blue) {
                return std::array<std::uint8_t, 4>{ red, green, blue, 255 };
            };
            const std::array<std::uint8_t, 4> redTexel = makeSolid(255, 0, 0);
            const std::array<std::uint8_t, 4> greenTexel = makeSolid(0, 255, 0);
            // Sixty-four texels for sixty-four columns, so every pixel samples exactly one texel
            // centre and no filtering weight can enter the answer. Green for the first half, blue
            // for the second.
            std::array<std::uint8_t, static_cast<std::size_t>(size) * 4> strip{};
            for (std::uint32_t texel = 0; texel < size; ++texel)
                strip[texel * 4 + (texel < size / 2 ? 1 : 2)] = 255;

            const MipLevel wide{ 0, size, 1 };
            const std::array<TextureData, 3> textures{
                describeTexel(redTexel),
                describeTexel(greenTexel),
                TextureData{
                    .mFormat = TextureFormat::Rgba8Unorm,
                    .mWidth = size,
                    .mHeight = 1,
                    .mBytes = std::as_bytes(std::span(strip)),
                    .mLevels = std::span(&wide, 1),
                },
            };

            const std::array positions = cardAt(0.0f);
            constexpr std::array<float, 2> firstMask{ 1.0f, 0.0f };
            constexpr std::array<float, 2> secondMask{ 0.0f, 1.0f };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            /// @param second the texture slot and diffuse transform of the layer on the right.
            /// @param colours the ground's vertex colours, which tint it where any are given.
            const auto render = [&](TextureIndex second, const osg::Vec4f& secondTransform,
                                    std::span<const osg::Vec3f> colours = {}) {
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = positions,
                        .mTexCoords = sQuadUv,
                        .mColours = colours,
                        .mIndices = sQuadIndices });
                scene.textures().add(VFS::Path::NormalizedView("red.dds"));
                scene.textures().add(VFS::Path::NormalizedView("green.dds"));
                scene.textures().add(VFS::Path::NormalizedView("strip.dds"));

                const std::array layers{
                    Testing::layerOf(TextureIndex(0), scene.materials().addMask(firstMask), 2, 1),
                    Testing::layerOf(second, scene.materials().addMask(secondMask), 2, 1, secondTransform),
                };
                const Rtx::Run run = scene.materials().addLayers(layers);

                Material material;
                material.mKind = MaterialKind::Terrain;
                material.mLayers = run;
                material.mVertexColour = colours.empty() ? VertexColour::None : VertexColour::Tint;

                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = scene.addMaterial(material) });

                const Frame frame = shoot(scene, textures, camera, size, Shot{ .mShow = SurfaceView::Albedo });
                EXPECT_EQ(frame.mHits, size * size);
                return frame.bytes();
            };

            const std::vector<std::uint8_t> ramp = render(TextureIndex(1), osg::Vec4f(1.0f, 1.0f, 0.0f, 0.0f));

            // **The ground is tinted by its vertex colours whole**, the shading the level painted
            // into them included, where a model takes their hue alone: a grey of a half darkens the
            // pure red layer to 0.5, which encodes to 188.
            const osg::Vec3f grey(0.5f, 0.5f, 0.5f);
            const std::vector<std::uint8_t> shaded = render(TextureIndex(1), osg::Vec4f(1.0f, 1.0f, 0.0f, 0.0f),
                std::array<osg::Vec3f, 4>{ grey, grey, grey, grey });

            // Column c samples u = (c + 0.5) / 64, so the two texel centres fall on columns 15.5 and
            // 47.5 and the middle of the ramp on column 31.5. Sampling either side of a boundary
            // would land on a value the ramp only reaches between pixels.
            const auto at = [&](const std::vector<std::uint8_t>& pixels, std::uint32_t column) {
                return &pixels[(std::size_t{ size / 2 } * size + column) * 4];
            };

            EXPECT_EQ(at(ramp, 0)[0], 255) << "pure first layer, red";
            EXPECT_EQ(at(ramp, 0)[1], 0);
            EXPECT_EQ(at(shaded, 0)[0], 188) << "a ground's vertex shading is kept";
            EXPECT_EQ(at(ramp, 63)[0], 0) << "pure second layer, green";
            EXPECT_EQ(at(ramp, 63)[1], 255);

            // Columns 31 and 32 straddle the halfway point by half a pixel each, so neither is an
            // even split and the two are mirror images. Column 31 samples u = 31.5 / 64 = 0.49219,
            // which is 0.48438 of the way from the first texel centre to the second, so the second
            // layer weighs that and the first weighs 0.51563. Encoded:
            //
            //   1.055 * 0.51563^(1/2.4) - 0.055 = 0.74547, or 190 of 255
            //   1.055 * 0.48438^(1/2.4) - 0.055 = 0.72503, or 185 of 255
            EXPECT_EQ(at(ramp, 31)[0], 190) << "the first layer, three sixty-fourths past centre";
            EXPECT_EQ(at(ramp, 31)[1], 185);
            EXPECT_EQ(at(ramp, 32)[0], 185) << "and the mirror of it on the other side";
            EXPECT_EQ(at(ramp, 32)[1], 190);

            // Outside the two centres the ramp is flat, which is the clamp doing its work: a mask
            // that wrapped would fold the far layer back over the near one at both edges.
            EXPECT_EQ(at(ramp, 15)[0], 255) << "still pure at the first texel centre";
            EXPECT_EQ(at(ramp, 48)[1], 255) << "and at the second";

            // The layer's own texture transform, proved by moving it under a fixed pixel. Column 63
            // samples u = 0.99219, which on the sixty-four-texel strip is texel 63's centre — the
            // blue half. Half a unit of offset puts the same pixel on texel 31, the green half, and
            // both are exact centres so the answer is a texel rather than a blend of two.
            const std::vector<std::uint8_t> blue = render(TextureIndex(2), osg::Vec4f(1.0f, 1.0f, 0.0f, 0.0f));
            const std::vector<std::uint8_t> green = render(TextureIndex(2), osg::Vec4f(1.0f, 1.0f, -0.5f, 0.0f));

            EXPECT_EQ(at(blue, 63)[2], 255) << "the strip's far half";
            EXPECT_EQ(at(blue, 63)[1], 0);
            EXPECT_EQ(at(green, 63)[1], 255) << "and its near half, half a coordinate back";
            EXPECT_EQ(at(green, 63)[2], 0);
        }

        /// **A ground that arrives past the runs' room keeps the ground before it.** A world opened at
        /// no room holds one red chunk, a layer and a weight; a green chunk arrives, and its layer and
        /// weight grow both tables. The growth copies what the tables held on the queue and stages
        /// only the arrival, so the red chunk still reads its own run: the corner is red, and the
        /// green chunk's card, a quarter the size at half the distance, covers the middle half.
        TEST_F(RtxVisibilityTest, aGroundArrivingPastTheRunsRoomKeepsTheGroundBeforeIt)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::size_t centre = centreValueOf(size);
            constexpr std::size_t corner = 0;

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            // Blue first, so a run read from a table the growth did not copy, all zeros, wears blue.
            constexpr std::array<std::uint8_t, 4> blueTexel{ 0, 0, 255, 255 };
            constexpr std::array<std::uint8_t, 4> redTexel{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> greenTexel{ 0, 255, 0, 255 };
            constexpr std::array<float, 1> whole{ 1.0f };
            const std::array positions = cardAt(0.0f);

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(
                scene, MeshArrays{ .mPositions = positions, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            const TextureIndex blue = scene.textures().add(VFS::Path::NormalizedView("blue.dds"));
            const TextureIndex red = scene.textures().add(VFS::Path::NormalizedView("red.dds"));
            const TextureIndex green = scene.textures().add(VFS::Path::NormalizedView("green.dds"));
            Testing::SceneHolds holds(scene);
            holds.mesh(mesh);

            const auto addChunk = [&](TextureIndex texture) {
                const std::array layers{ Testing::layerOf(texture, scene.materials().addMask(whole), 1, 1) };
                Material material;
                material.mKind = MaterialKind::Terrain;
                material.mLayers = scene.materials().addLayers(layers);
                const MaterialIndex chunk = scene.addMaterial(material);
                holds.material(chunk);
                return chunk;
            };
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = addChunk(red) });

            const std::array<TextureData, 3> textures{ describeTexel(blueTexel, blue), describeTexel(redTexel, red),
                describeTexel(greenTexel, green) };
            mRenderer.resize(size, size);
            Testing::standerOf(mRenderer).setScene(mRenderer, Rtx::SceneSlot::world(), scene, textures);
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });
            const Frame before = readFrame(size);
            EXPECT_EQ(before.byte(centre), 255) << "the red chunk, before any arrival";
            EXPECT_EQ(before.byte(centre + 1), 0);

            // Cleared as the uploader clears them, so what the next extend stages is the green chunk
            // alone.
            scene.clearArrivals();
            scene.placements().advance();
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            scene.placements().advance();

            const std::size_t layersBefore = scene.materials().getLayers().size();
            const std::size_t masksBefore = scene.materials().getMaskRuns().getEnd();
            const MaterialIndex arrived = addChunk(green);
            ASSERT_EQ(scene.materials().getLayers().size(), layersBefore + 1);
            ASSERT_EQ(scene.materials().getMaskRuns().getEnd(), masksBefore + 1);
            // With a mesh of its own, as a chunk arrives: an extend is what stages the runs.
            std::array<osg::Vec3f, 4> nearer{};
            for (std::size_t at = 0; at < nearer.size(); ++at)
                nearer[at] = positions[at] * 0.25f + osg::Vec3f(0.0f, -50.0f, 0.0f);
            const MeshIndex nearMesh = Testing::addMesh(
                scene, MeshArrays{ .mPositions = nearer, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            holds.mesh(nearMesh);
            scene.addInstance(MeshInstance{ .mMesh = nearMesh, .mMaterial = arrived });

            Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, {});
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });
            const Frame after = readFrame(size);
            EXPECT_EQ(after.byte(corner), 255) << "the red chunk's run, copied by the growth";
            EXPECT_EQ(after.byte(corner + 1), 0);
            EXPECT_EQ(after.byte(corner + 2), 0);
            EXPECT_EQ(after.byte(centre), 0) << "the green chunk's run, staged as it arrived";
            EXPECT_EQ(after.byte(centre + 1), 255);
        }

        /// **A tile runs the kernel of the most its solids ask** (`stageClassOf`, `STAGE_LIST_SOLID`): a 16 by 16
        /// frame of eight tiles, two across the stored halves and four down, of a red wall with no map, and a green
        /// card wearing a specular map in front of part of it. The trace lists every tile once, under the maps where
        /// any pixel of it shows the card, and the plain one where none does, and none under a relief, which no
        /// material carries. A tile is placed by its pixels' stored places (`storedOf`), as the stages run it.
        TEST_F(RtxVisibilityTest, aTileIsListedUnderTheMostItsSolidsAsk)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr std::array<std::uint8_t, 4> redTexel{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> greenTexel{ 0, 255, 0, 255 };
            constexpr std::array<std::uint8_t, 4> mapTexel{ 0, 128, 255, 255 };
            const std::array<TextureData, 3> textures{ describeTexel(redTexel, TextureIndex(0)),
                describeTexel(greenTexel, TextureIndex(1)), describeTexel(mapTexel, TextureIndex(2)) };

            SceneDesc scene(identities);
            const TextureIndex red = scene.textures().add(VFS::Path::NormalizedView("red.dds"));
            const TextureIndex green = scene.textures().add(VFS::Path::NormalizedView("green.dds"));
            const TextureIndex map = scene.textures().add(
                VFS::Path::NormalizedView("green_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
            scene.addInstance(MeshInstance{
                .mMesh = Testing::addMesh(
                    scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                .mMaterial = scene.addMaterial(Material{ .mDiffuse = red }) });
            scene.addInstance(MeshInstance{
                .mMesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = uprightQuadAt(15.0f, -50.0f, osg::Vec2f(-12.0f, 7.0f)),
                        .mTexCoords = sQuadUv,
                        .mIndices = sQuadIndices }),
                .mMaterial = scene.addMaterial(Material{ .mDiffuse = green, .mSpecular = map, .mTwoSided = true }) });

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            ASSERT_EQ(shoot(scene, textures, camera, size).mHits, size * size) << "the wall fills the frame";

            std::vector<float> albedo;
            mProbe.readChannel(Channel::Albedo, albedo);
            ASSERT_EQ(albedo.size(), std::size_t{ size } * size * 4);
            const std::uint32_t tiles = Shaders::stageTileCount(size, size);
            ASSERT_EQ(tiles, 8u);
            const std::uint32_t swap = Shaders::fieldSwapOf(camera.mFrame);
            const auto tileWord = [&](std::uint32_t x, std::uint32_t y) {
                const Shaders::uvec2 stored = Shaders::storedOf(Shaders::uvec2(x, y), swap, size);
                return stored.x() / Shaders::TRACE_WORKGROUP_WIDTH
                    | (stored.y() / Shaders::TRACE_WORKGROUP_HEIGHT) << 16u;
            };
            std::vector<std::uint32_t> mapped;
            std::vector<std::uint32_t> every;
            for (std::uint32_t y = 0; y < size; ++y)
                for (std::uint32_t x = 0; x < size; ++x)
                {
                    const std::uint32_t word = tileWord(x, y);
                    every.push_back(word);
                    if (albedo[(std::size_t{ y } * size + x) * 4 + 1] > 0.5f)
                        mapped.push_back(word);
                }
            ASSERT_FALSE(mapped.empty()) << "the card stands in no pixel";
            const auto distinct = [](std::vector<std::uint32_t> words) {
                std::ranges::sort(words);
                const auto [first, last] = std::ranges::unique(words);
                words.erase(first, last);
                return words;
            };
            const std::vector<std::uint32_t> allTiles = distinct(every);
            const std::vector<std::uint32_t> mappedTiles = distinct(mapped);
            ASSERT_EQ(allTiles.size(), tiles);
            ASSERT_LT(mappedTiles.size(), allTiles.size()) << "the card stands in every tile";
            std::vector<std::uint32_t> plainTiles;
            std::ranges::set_difference(allTiles, mappedTiles, std::back_inserter(plainTiles));

            std::vector<std::uint32_t> words;
            mProbe.readStageTiles(words);
            const auto listed = [&](std::uint32_t list) {
                const std::uint32_t count = words[4 * list + 3];
                const auto start = words.begin() + Shaders::STAGE_TILES_HEAD_WORDS + std::ptrdiff_t{ list } * tiles;
                return distinct(std::vector<std::uint32_t>(start, start + count));
            };
            EXPECT_EQ(listed(Shaders::STAGE_LIST_SOLID + Shaders::STAGE_CLASS_PLAIN), plainTiles);
            EXPECT_EQ(listed(Shaders::STAGE_LIST_SOLID + Shaders::STAGE_CLASS_MAPS), mappedTiles);
            EXPECT_EQ(words[4 * (Shaders::STAGE_LIST_SOLID + Shaders::STAGE_CLASS_RELIEF) + 3], 0u)
                << "a tile listed under a relief no material carries";
        }

        /// **A tile with no map holds no lobe, whatever the frame before left there**: its kernel of `direct` writes no
        /// lobe's channel, and a frame with the maps clears none (`GBuffer::begin`), so the trace writes no lobe at
        /// every pixel of such a frame. A glossy metal wall under a lamp first, whose lobe fills `CHANNEL_SPECULAR`;
        /// then the same frame's wall with no map and a green card wearing one in front of part of it: every pixel
        /// of the wall holds no lobe, nought and `SPECULAR_NO_LOBE`, in its tiles of the plain kernel and beside the
        /// card's alike.
        TEST_F(RtxVisibilityTest, aTileWithNoMapHoldsNoLobeWhateverTheFrameBeforeLeft)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr std::array<std::uint8_t, 4> redTexel{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> greenTexel{ 0, 255, 0, 255 };
            constexpr std::array<std::uint8_t, 4> metalTexel{ 255, 40, 255, 255 };
            const std::array<TextureData, 3> textures{ describeTexel(redTexel, TextureIndex(0)),
                describeTexel(greenTexel, TextureIndex(1)), describeTexel(metalTexel, TextureIndex(2)) };
            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto wallScene = [&](bool glossy) {
                SceneDesc scene(identities);
                const TextureIndex red = scene.textures().add(VFS::Path::NormalizedView("red.dds"));
                const TextureIndex green = scene.textures().add(VFS::Path::NormalizedView("green.dds"));
                const TextureIndex map = scene.textures().add(
                    VFS::Path::NormalizedView("metal_spec.dds"), TextureWrap::Repeat, TextureEncoding::Data);
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(
                        scene, MeshArrays{ .mPositions = sWallQuad, .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                    .mMaterial = scene.addMaterial(Material{ .mDiffuse = red, .mSpecular = glossy ? map : sNoRow }) });
                if (!glossy)
                    scene.addInstance(MeshInstance{
                        .mMesh = Testing::addMesh(scene,
                            MeshArrays{ .mPositions = uprightQuadAt(15.0f, -50.0f, osg::Vec2f(-12.0f, 7.0f)),
                                .mTexCoords = sQuadUv,
                                .mIndices = sQuadIndices }),
                        .mMaterial
                        = scene.addMaterial(Material{ .mDiffuse = green, .mSpecular = map, .mTwoSided = true }) });
                scene.addLight(Light{
                    .mPosition = osg::Vec3f(0.0f, -50.0f, 0.0f),
                    .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                    .mReach = 500.0f,
                });
                return scene;
            };

            std::vector<float> lobes;
            ASSERT_EQ(shoot(wallScene(true), textures, camera, size).mHits, size * size);
            mProbe.readChannel(Channel::Specular, lobes);
            ASSERT_EQ(lobes.size(), std::size_t{ size } * size * 4);
            EXPECT_GT(std::ranges::max(lobes), 0.0f) << "the glossy wall left no lobe for the next frame to keep";

            ASSERT_EQ(shoot(wallScene(false), textures, camera, size).mHits, size * size);
            std::vector<float> albedo;
            mProbe.readChannel(Channel::Albedo, albedo);
            mProbe.readChannel(Channel::Specular, lobes);
            std::size_t wall = 0;
            for (std::size_t pixel = 0; pixel < std::size_t{ size } * size; ++pixel)
            {
                // The wall's albedo is red, and the metal card's diffuse half nought.
                if (!(albedo[pixel * 4] > 0.5f))
                    continue;
                ++wall;
                EXPECT_EQ(lobes[pixel * 4], 0.0f) << "pixel " << pixel;
                EXPECT_EQ(lobes[pixel * 4 + 3], Shaders::SPECULAR_NO_LOBE) << "pixel " << pixel;
            }
            EXPECT_GT(wall, std::size_t{ size } * size / 2) << "the card hides the wall";
        }

        /// **Every landing of a list longer than a row of its dispatch is visited** (`growDispatch`). The
        /// eye stands inside a closed box, so every pixel's bounce lands: 384 by 384 is 147,456
        /// landings, 4,608 workgroups of 32 over both runs, four rows of `STAGE_DISPATCH_ROW` and part
        /// of a fifth. The sun stands up and lights nothing in the box, so both runs hold landings
        /// (`indirectGatherDrawn`). The walls glow and then go dark: a landing visited brings back
        /// less once they do, and one left out keeps the glow the frame before brought it.
        ///
        /// **And every bounce ray's landing is visited, each worth its share**, in both runs: the box is
        /// a furnace, so whatever direction a ray takes it lands on a wall glowing `G`, and `N` rays
        /// each worth `1 / N` bring back `G` again — exactly, for a power of two, a sum of halves. A
        /// ray's list left unvisited, or a ray worth one, moves the pixel off it. **Three rays within
        /// a step of `G` a store**: each ray's sum is stored in the channel's halves, and how a store
        /// rounds to a half is the device's (`aPackedHalfLandsBesideItsValueAndNearestHalfOnTheNearest`),
        /// so a third, which no half holds, lands up to a step off at each of the three — every
        /// channel of RADV's integrated GPU came back off `G` — where a ray left out is a third of `G` off.
        TEST_F(RtxVisibilityTest, everyLandingOfAListLongerThanARowIsVisited)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 384;
            constexpr std::size_t pixels = std::size_t{ size } * size;
            constexpr float half = 100.0f;

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f), 60.0f, size, size, 10000.0f);
            camera.mSun = Shaders::sunSource(osg::Vec3f(0.3f, 0.2f, 1.0f), osg::Vec3f(3.0f, 3.0f, 3.0f));

            const auto box = [&](const osg::Vec3f& glow) {
                SceneDesc scene(identities);
                const MaterialIndex walls = scene.addMaterial(Material{
                    .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f), .mEmissiveColour = glow, .mTwoSided = true });
                addBox(scene, half, walls, walls);
                return scene;
            };
            const auto indirect = [&](const SceneDesc& scene, std::uint32_t rays) {
                std::vector<float> read;
                EXPECT_EQ(shoot(scene, {}, camera, size, { .mBounceRays = rays }).mHits, pixels);
                mProbe.readChannel(Channel::Indirect, read);
                EXPECT_EQ(read.size(), pixels * 4);
                return read;
            };

            const osg::Vec3f glow(1.0f, 1.0f, 1.0f);
            const std::vector<float> glowing = indirect(box(glow), 1);

            // Both runs fill the list in an unspecified order. Every ray lands, and for an ordinary
            // diffuse draw the word must still equal the original two coordinates.
            std::vector<std::uint32_t> words;
            mProbe.readStageTiles(words);
            const std::size_t first
                = Shaders::STAGE_TILES_HEAD_WORDS + Shaders::STAGE_LISTS * Shaders::stageTileCount(size, size);
            ASSERT_EQ(words.size(), first + pixels);
            std::span landings = std::span(words).subspan(first);
            std::ranges::sort(landings);
            std::vector<std::uint32_t> expected;
            expected.reserve(pixels);
            for (std::uint32_t y = 0; y < size; ++y)
                for (std::uint32_t x = 0; x < size; ++x)
                    expected.push_back(x | (y << 16));
            EXPECT_TRUE(std::ranges::equal(landings, expected));

            const std::vector<float> dark = indirect(box(osg::Vec3f()), 1);
            ASSERT_EQ(dark.size(), glowing.size());
            std::size_t kept = 0;
            for (std::size_t pixel = 0; pixel < pixels; ++pixel)
            {
                const float before = glowing[pixel * 4] + glowing[pixel * 4 + 1] + glowing[pixel * 4 + 2];
                const float after = dark[pixel * 4] + dark[pixel * 4 + 1] + dark[pixel * 4 + 2];
                kept += after < before ? 0 : 1;
            }
            EXPECT_EQ(kept, 0u) << "landings no workgroup visited";

            // **No bounce traced**: the walls' glow reaches no wall, and each pixel holds the surface's
            // own ambient at its occlusion ray's answer, a whole 0.2 or nothing.
            const float fromSky = camera.mAmbientFromSky;
            camera.mAmbientFromSky = 0.0f;
            camera.mSurfaceAmbient = osg::Vec3f(0.2f, 0.2f, 0.2f);
            EXPECT_EQ(shoot(box(glow), {}, camera, size, { .mIndirect = false }).mHits, pixels);
            std::vector<float> unbounced;
            mProbe.readChannel(Channel::Indirect, unbounced);
            std::vector<float> noFill;
            mProbe.readChannel(Channel::Fill, noFill);
            camera.mAmbientFromSky = fromSky;
            float brightest = 0.0f;
            float brightestFill = 0.0f;
            for (std::size_t pixel = 0; pixel < pixels; ++pixel)
            {
                brightest = std::max(brightest, unbounced[pixel * 4]);
                brightestFill = std::max(brightestFill, noFill[pixel * 4]);
            }
            EXPECT_FLOAT_EQ(brightest, 0.2f);
            EXPECT_EQ(brightestFill, 0.0f) << "whose light is the fill whole, which no channel keeps apart";

            for (const std::uint32_t rays : { 2u, 3u, 4u })
            {
                const std::vector<float> averaged = indirect(box(glow), rays);
                ASSERT_EQ(averaged.size(), glowing.size());
                const bool halves = (rays & (rays - 1)) == 0;
                std::size_t off = 0;
                for (std::size_t value = 0; value < glowing.size(); value += 4)
                    for (std::size_t channel = 0; channel < 3; ++channel)
                    {
                        const float g = glowing[value + channel];
                        const float slack = halves ? 0.0f : static_cast<float>(rays) * Testing::halfStepAt(g);
                        off += std::abs(averaged[value + channel] - g) <= slack ? 0 : 1;
                    }
                EXPECT_EQ(off, 0u) << rays << " rays: channels off the furnace's G";
            }
        }

        TEST_F(RtxVisibilityTest, aLandingKeepsTheWeightOfBothFacesOfAMaskedSheet)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 17;
            TestTexture white;
            paintOpaqueSheet(white);
            auto camera = Testing::makeCamera(osg::Vec3f(), osg::Vec3f(0.0f, 1.0f, 0.0f), 60.0f, size, size, 10000.0f);
            unlit(camera);
            for (bool sheet : { false, true })
            {
                SceneDesc scene(identities);
                const MaterialIndex walls = scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f),
                    .mEmissiveColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                    .mTwoSided = true });
                addBox(scene, 100.0f, walls, walls);
                Material card;
                card.mDiffuse = scene.textures().add(VFS::Path::NormalizedView("sheet.dds"));
                card.mAlphaMode = AlphaMode::Cutout;
                card.mAlphaTest.mReference = 0.5f;
                const auto positions = uprightQuadAt(20.0f, 10.0f);
                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(scene,
                        MeshArrays{ .mPositions = positions, .mTexCoords = sQuadUv, .mIndices = sQuadIndices },
                        FoldedShape{ .mSheet = sheet }),
                    .mMaterial = scene.addMaterial(card) });

                // The same wall radiance on either side makes the old cosine weight exact for every draw.
                const float wall = 0.5f * Shaders::EMISSIVE_INTENSITY;
                const float weight = 1.0f + (sheet ? Shaders::SHEET_TRANSMISSION : 0.0f);
                for (std::uint32_t rays : { 1u, 4u })
                {
                    ASSERT_EQ(shoot(scene, std::span(&white.mData, 1), camera, size, { .mBounceRays = rays }).mHits,
                        size * size);
                    std::vector<float> indirect;
                    mProbe.readChannel(Channel::Indirect, indirect);
                    ASSERT_EQ(indirect.size(), std::size_t{ size } * size * 4);
                    for (std::size_t value = 0; value < indirect.size(); value += 4)
                        EXPECT_EQ(indirect[value], wall * weight) << sheet << " at " << value / 4 << " with " << rays;
                }
            }
        }

        /// **Each bounce ray takes a direction of its own, from the solid the eye found.** The box again,
        /// dark but for the wall behind the eye, which glows `G`: what one ray brings back is `G` where
        /// it lands on that wall and nought where it lands on another, so `N` rays bring back `k G / N`,
        /// `k` the rays that met it — exactly, for a power of two. Rays that all took one direction
        /// would leave every pixel at nought or `G`; four that took their own leave many at every step
        /// between. **And every ray leaves the solid**: the share of rays that met the wall, over the
        /// frame, is one ray's over four frames, to four standard errors of 16,384 draws of a share
        /// near a fifth, 0.0125. A ray that left the ray before it's landing would meet it less, and
        /// from its own glowing wall never.
        TEST_F(RtxVisibilityTest, eachBounceRayTakesADirectionOfItsOwn)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr float half = 100.0f;

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f), 30.0f, size, size, 10000.0f);

            SceneDesc scene(identities);
            const MaterialIndex dark
                = scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f), .mTwoSided = true });
            const MaterialIndex glowing = scene.addMaterial(Material{ .mDiffuseColour = osg::Vec3f(0.5f, 0.5f, 0.5f),
                .mEmissiveColour = osg::Vec3f(1.0f, 1.0f, 1.0f),
                .mTwoSided = true });
            const std::array<std::array<osg::Vec3f, 4>, 6> faces{ {
                sheetAt(half, -half),
                sheetAt(half, half),
                uprightQuadAt(half, -half),
                uprightQuadAt(half, half),
                { osg::Vec3f(-half, -half, -half), osg::Vec3f(-half, half, -half), osg::Vec3f(-half, half, half),
                    osg::Vec3f(-half, -half, half) },
                { osg::Vec3f(half, -half, -half), osg::Vec3f(half, half, -half), osg::Vec3f(half, half, half),
                    osg::Vec3f(half, -half, half) },
            } };
            for (std::size_t face = 0; face < faces.size(); ++face)
                addQuad(scene, faces[face], face == 2 ? glowing : dark);

            const auto indirect = [&](std::uint32_t rays) {
                std::vector<float> read;
                EXPECT_EQ(shoot(scene, {}, camera, size, { .mBounceRays = rays }).mHits, size * size);
                mProbe.readChannel(Channel::Indirect, read);
                EXPECT_EQ(read.size(), std::size_t{ size } * size * 4);
                return read;
            };

            const std::vector<float> one = indirect(1);
            const float lit = *std::max_element(one.begin(), one.end());
            ASSERT_GT(lit, 0.0f) << "no ray met the glowing wall, so this proves nothing";

            constexpr std::uint32_t rays = 4;
            const std::vector<float> four = indirect(rays);
            ASSERT_EQ(four.size(), one.size());
            std::size_t off = 0;
            std::size_t between = 0;
            for (std::size_t value = 0; value < four.size(); value += 4)
            {
                const float met = four[value] / lit * static_cast<float>(rays);
                off += met == std::round(met) && met >= 0.0f && met <= static_cast<float>(rays) ? 0 : 1;
                between += met > 0.0f && met < static_cast<float>(rays) ? 1 : 0;
            }
            EXPECT_EQ(off, 0u) << "pixels not a whole number of quarters of the wall's glow";

            double sharedFour = 0.0;
            for (std::size_t value = 0; value < four.size(); value += 4)
                sharedFour += static_cast<double>(four[value] / lit);
            double sharedOne = 0.0;
            for (std::uint32_t frame = 0; frame < rays; ++frame)
            {
                Shaders::VisibilityConstants framed = camera;
                framed.mFrame = frame + 1;
                std::vector<float> read;
                EXPECT_EQ(shoot(scene, {}, framed, size).mHits, size * size);
                mProbe.readChannel(Channel::Indirect, read);
                for (std::size_t value = 0; value < read.size(); value += 4)
                    sharedOne += static_cast<double>(read[value] / lit) / rays;
            }
            const double pixels = static_cast<double>(size) * size;
            EXPECT_NEAR(sharedFour / pixels, sharedOne / pixels, 0.0125) << "the share of rays that met the wall";
            EXPECT_GT(between * 4, std::size_t{ size } * size) << "pixels between nought and G, which one shared "
                                                                  "direction would leave none of";
        }

        /// **A footprint is read along its long axis only as far as the setting lets it.** Ground seen
        /// seven degrees off the grazing line, through a two-degree frame of sixteen pixels, painted
        /// in stripes a texel wide that run away from the eye: level nought is 64 and 192 by turns
        /// across the frame, and every level past it is the stripes averaged, 128.
        ///
        /// Each pixel's cone is `2 tan(1°) / 16 = 0.00218` wide per unit it travels, and it meets the
        /// ground between 710 and 940 units off at a facing of 0.141 to 0.106, so across the ray its
        /// footprint is 1.55 to 2.05 units and along the ray, where it stretches by one over the
        /// facing, 11 to 19. A texel is 3.5 units: 0.44 to 0.59 of one across and 3.1 to 5.5 along.
        ///
        /// - At one, the read takes the long axis for both, which is level 1.6 to 2.5, all of it
        ///   stripes averaged — 128 in every pixel, which is 0.50196 in light and encodes to
        ///   `1.055 * 0.50196^(1/2.4) - 0.055 = 0.73667`, or 188 of 255.
        /// - At sixteen, the ratio of the two axes, 7 to 9.4, is inside what the filter takes, so it
        ///   reads at the short axis's level, which is under nought, and the stripes come back
        ///   through: pixels darker and brighter than the average both.
        ///
        /// The setting moved under a scene already standing reads as a scene built with it, both ways,
        /// because a player moves it in the menu with the world loaded.
        TEST_F(RtxVisibilityTest, aFootprintIsReadAlongItsLongAxisOnlyAsFarAsTheSettingLetsIt)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr std::uint32_t extent = 8;
            constexpr float texel = 3.5f;
            constexpr float perUv = texel * extent;

            Testing::TestTexture stripes;
            for (std::uint32_t level = 0, side = extent; side > 0; ++level, side /= 2)
            {
                stripes.mLevels.push_back(MipLevel{ static_cast<std::uint32_t>(stripes.mBytes.size()), side, side });
                for (std::uint32_t y = 0; y < side; ++y)
                    for (std::uint32_t x = 0; x < side; ++x)
                    {
                        const std::uint8_t tone = level > 0 ? 128 : (x % 2 == 0 ? 64 : 192);
                        stripes.mBytes.insert(stripes.mBytes.end(), { tone, tone, tone, 255 });
                    }
            }
            stripes.describe(extent, extent, "stripes");

            const std::array<osg::Vec3f, 4> ground{
                osg::Vec3f(-400.0f, 0.0f, 0.0f),
                osg::Vec3f(400.0f, 0.0f, 0.0f),
                osg::Vec3f(400.0f, 4000.0f, 0.0f),
                osg::Vec3f(-400.0f, 4000.0f, 0.0f),
            };
            std::array<osg::Vec2f, 4> uv;
            for (std::size_t corner = 0; corner < ground.size(); ++corner)
                uv[corner] = osg::Vec2f(ground[corner].x(), ground[corner].y()) / perUv;

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(
                scene, MeshArrays{ .mPositions = ground, .mTexCoords = uv, .mIndices = sQuadIndices });
            const MaterialIndex material = scene.addMaterial(
                Material{ .mDiffuse = scene.textures().add(VFS::Path::NormalizedView("stripes.dds")) });
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, 0.0f, 100.0f), osg::Vec3f(0.0f, 800.0f, 0.0f), 2.0f, size, size, 10000.0f);

            const auto shownWith = [&](std::uint32_t anisotropy, bool built) {
                const Frame frame = shoot(scene, std::span(&stripes.mData, 1), camera, size,
                    Shot{ .mShow = SurfaceView::Albedo, .mAnisotropy = anisotropy, .mSetScene = built });
                EXPECT_EQ(frame.mHits, size * size);

                std::vector<std::int32_t> shown(std::size_t{ size } * size);
                for (std::size_t pixel = 0; pixel < shown.size(); ++pixel)
                    shown[pixel] = frame.byte(pixel * 4);
                return shown;
            };

            const std::vector<std::int32_t> isotropic = shownWith(1, true);
            for (std::size_t pixel = 0; pixel < isotropic.size(); ++pixel)
                ASSERT_EQ(isotropic[pixel], 188) << "pixel " << pixel << ": the stripes averaged, at one";

            const std::vector<std::int32_t> along = shownWith(16, false);
            EXPECT_LT(*std::min_element(along.begin(), along.end()), 188) << "a dark stripe resolved, at sixteen";
            EXPECT_GT(*std::max_element(along.begin(), along.end()), 188) << "and a bright one";
            EXPECT_EQ(shownWith(16, true), along) << "moved under the standing scene, as one built at sixteen";

            EXPECT_EQ(shownWith(1, false), isotropic) << "and moved back to one";
        }

        /// Ground inside the active grid shows the eye its stack and gives a bounce its composite
        /// (`GroundFlattening::Undetailed`, `MATERIAL_STACKED_SEEN`).
        ///
        /// **A wall of ground lit square by the sun, over a grey floor the sun only grazes**, under a
        /// black sky: the floor's light is all bounced off the wall, so its colour is the wall's
        /// albedo where the floor's bounces met it. The stack is red and the composite stood beside
        /// it green, as no bake would leave it, so which of the two a hit read is the colour it
        /// shows, and the other channel is nought exactly: nothing else in the scene has colour.
        /// Under `Undetailed` the eye on the wall reads red and the floor's bounces green; with no
        /// composite, both red; and under `Every` both green. **A composite on a chunk that asked
        /// for none is read by the eye as `Undetailed`'s is not**: only `Every` lets the eye read
        /// one, whatever else the row holds.
        TEST_F(RtxVisibilityTest, groundInsideTheActiveGridShowsTheEyeItsStackAndABounceItsComposite)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 16;
            constexpr std::array<std::uint8_t, 4> sRed{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> sGreen{ 0, 255, 0, 255 };
            const std::array<TextureData, 2> textures{ describeTexel(sRed, TextureIndex(0)),
                describeTexel(sGreen, TextureIndex(1)) };

            const osg::Vec3f facing(0.0f, -1.0f, 0.0f);
            const std::array normals{ facing, facing, facing, facing };
            const std::array wall = uprightQuadAt(4000.0f, 0.0f);
            const std::array floor{ osg::Vec3f(-4000.0f, -4000.0f, -100.0f), osg::Vec3f(4000.0f, -4000.0f, -100.0f),
                osg::Vec3f(4000.0f, 0.0f, -100.0f), osg::Vec3f(-4000.0f, 0.0f, -100.0f) };

            const auto sceneFor = [&](const GroundFlattening flattening, const bool composite) {
                SceneDesc scene(identities);
                scene.textures().add(VFS::Path::NormalizedView("red.dds"));
                const TextureIndex green = scene.textures().add(VFS::Path::NormalizedView("green.dds"));

                const std::array layers{ Testing::layerOf(TextureIndex(0)) };
                Material ground;
                ground.mKind = MaterialKind::Terrain;
                ground.mLayers = scene.materials().addLayers(layers);
                ground.mFlatten = flattening;
                if (composite)
                    ground.mDiffuse = green;

                scene.addInstance(MeshInstance{
                    .mMesh = Testing::addMesh(scene,
                        MeshArrays{
                            .mPositions = wall, .mNormals = normals, .mTexCoords = sQuadUv, .mIndices = sQuadIndices }),
                    .mMaterial = scene.addMaterial(ground) });
                addQuad(scene, floor);
                return scene;
            };

            // The sun along the wall's normal, square to it and grazing the floor; nothing else lights.
            const auto lit = [](Shaders::VisibilityConstants camera) {
                camera.mSun = Shaders::sunSource(osg::Vec3f(0.0f, -1.0f, 0.0f), osg::Vec3f(4.0f, 4.0f, 4.0f));
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                camera.mAmbient = osg::Vec3f();
                camera.mAmbientFromSky = 1.0f;
                return camera;
            };
            const Shaders::VisibilityConstants onTheWall = lit(Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 100000.0f));
            const Shaders::VisibilityConstants onTheFloor = lit(Testing::makeCamera(
                osg::Vec3f(0.0f, -200.0f, 0.0f), osg::Vec3f(0.0f, -150.0f, -100.0f), 60.0f, size, size, 100000.0f));

            struct Case
            {
                GroundFlattening mFlattening;
                bool mComposite;
            };
            for (const Case& one : { Case{ GroundFlattening::None, false }, Case{ GroundFlattening::Undetailed, true },
                     Case{ GroundFlattening::Every, true }, Case{ GroundFlattening::None, true } })
            {
                const GroundFlattening flattening = one.mFlattening;
                const SceneDesc scene = sceneFor(flattening, one.mComposite);
                const bool eyeGreen = flattening == GroundFlattening::Every;
                const bool bounceGreen = one.mComposite;
                const std::string name = std::to_string(static_cast<std::int32_t>(flattening))
                    + (one.mComposite ? " with a composite" : "");

                const Frame wallSeen = shoot(scene, textures, onTheWall, size, Shot{ .mShow = SurfaceView::Albedo });
                EXPECT_EQ(wallSeen.mHits, size * size);
                EXPECT_EQ(wallSeen.mean(eyeGreen ? 0 : 1), 0.0f) << "the eye read the other image, " << name;
                EXPECT_GT(wallSeen.mean(eyeGreen ? 1 : 0), 0.9f) << "the eye read neither, " << name;

                const Frame floorLit = shoot(scene, textures, onTheFloor, size, Shot{ .mFrames = 16 });
                EXPECT_EQ(floorLit.mean(bounceGreen ? 0 : 1), 0.0f) << "a bounce read the other image, " << name;
                EXPECT_GT(floorLit.mean(bounceGreen ? 1 : 0), 0.01f)
                    << "the floor took no bounce off the wall, " << name;
            }
        }

        /// **Ground sums its layers' maps by the weights it sums their albedo by**: the normals, and
        /// how much of it reflects and how rough — and a flattened chunk reflects as the stack does.
        ///
        /// The two-layer card above facing the eye along -y, with its normals stated so. Layer zero,
        /// on the left, is a Lambert layer with a normal map of `(191, 128, 221)`, the tangent-space
        /// normal `(0.498039, 0.003922, 0.733333)`. Layer one is authored: a `_diffusespec` whose
        /// alpha paints a roughness of 64 of 255, 0.250980, and no normal map.
        ///
        /// **The frame is the layers' one**: the tangent x less its part along N, the bitangent
        /// `cross(N, T)` — for N of `(0, -1, 0)` that is `(0, 0, 1)` — and N. Column 0 is layer zero alone, so its
        /// normal is `normalize(0.498039 x + 0.003922 z - 0.733333 y)`, and it has no lobe: a roughness of one and no
        /// reflectance. Column 63 is layer one alone: N, its roughness, and `DIELECTRIC_F0`. Column 31 weighs layer one
        /// 0.484375 (the ramp above), so it reflects 0.484375 of 0.04 at a roughness of `0.515625 + 0.484375 ×
        /// 0.250980`, under the blend of the two normals.
        ///
        /// **Flattened, the chunk reads its gloss**: a reflectance of `DIELECTRIC_F0` times its red and
        /// a roughness of its green, under the card's own normal. The game's `CompositeQueue` bakes
        /// the two images; here they are stood as the textures a bake leaves, a gloss of
        /// `(128, 64)`, since this renderer has no queue and `RtxGroundCompositePassTest` holds the
        /// bake to the stack.
        ///
        /// **And a map that stands in is no map**, one slot at a time: the leaning normal map
        /// standing in leaves the card's own normal in every column, the authored texture standing
        /// in leaves a Lambert layer that reflects nothing at a roughness of one, and so does the
        /// gloss standing in under a flattened chunk.
        TEST_F(RtxVisibilityTest, groundSumsItsLayersMapsByTheWeightsItsAlbedoIsSummedBy)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;
            constexpr std::array<std::uint8_t, 4> sRed{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> sLeaning{ 191, 128, 221, 255 };
            constexpr std::array<std::uint8_t, 4> sAuthored{ 128, 128, 128, 64 };
            constexpr std::array<std::uint8_t, 4> sGloss{ 128, 64, 0, 255 };
            const std::array<TextureData, 4> textures{ describeTexel(sRed, TextureIndex(0)),
                describeTexel(sLeaning, TextureIndex(1)), describeTexel(sAuthored, TextureIndex(2)),
                describeTexel(sGloss, TextureIndex(3)) };

            const osg::Vec3f facing(0.0f, -1.0f, 0.0f);
            const std::array normals{ facing, facing, facing, facing };
            const std::array positions = cardAt(0.0f);
            constexpr std::array<float, 2> firstMask{ 1.0f, 0.0f };
            constexpr std::array<float, 2> secondMask{ 0.0f, 1.0f };

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            // The three columns of the middle row, in the view `show`, with the texture in slot
            // `standsIn` described as the stand-in.
            const auto render
                = [&](SurfaceView show, bool flattened, std::optional<TextureIndex> standsIn = std::nullopt) {
                      std::array<TextureData, 4> described = textures;
                      if (standsIn.has_value())
                          described[standsIn->at()].mSource = TextureSource::StandIn;

                      SceneDesc scene(identities);
                      const MeshIndex mesh = Testing::addMesh(scene,
                          MeshArrays{ .mPositions = positions,
                              .mNormals = normals,
                              .mTexCoords = sQuadUv,
                              .mIndices = sQuadIndices });
                      scene.textures().add(VFS::Path::NormalizedView("red.dds"));
                      scene.textures().add(
                          VFS::Path::NormalizedView("red_nh.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
                      scene.textures().add(VFS::Path::NormalizedView("grey_diffusespec.dds"));
                      scene.textures().add(
                          VFS::Path::NormalizedView("gloss.dds"), TextureWrap::Repeat, TextureEncoding::Data);

                      std::array layers{
                          Testing::layerOf(TextureIndex(0), scene.materials().addMask(firstMask), 2, 1),
                          Testing::layerOf(TextureIndex(2), scene.materials().addMask(secondMask), 2, 1),
                      };
                      layers[0].mNormal = 1;
                      layers[1].mFlags = Shaders::LAYER_AUTHORED;

                      Material material;
                      material.mKind = MaterialKind::Terrain;
                      material.mLayers = scene.materials().addLayers(layers);
                      material.mLayersMapped = true;
                      if (flattened)
                      {
                          material.mFlatten = GroundFlattening::Every;
                          material.mDiffuse = TextureIndex(0);
                          material.mSpecular = TextureIndex(3);
                      }

                      scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = scene.addMaterial(material) });

                      const Frame frame = shoot(scene, described, camera, size, Shot{ .mShow = show });
                      EXPECT_EQ(frame.mHits, size * size);

                      std::array<osg::Vec3f, 3> columns;
                      for (std::size_t at = 0; at < columns.size(); ++at)
                      {
                          const std::uint32_t column = std::array{ 0u, 31u, 63u }[at];
                          const std::size_t value = (std::size_t{ size / 2 } * size + column) * 4;
                          columns[at] = osg::Vec3f(frame.at(value), frame.at(value + 1), frame.at(value + 2));
                      }
                      return columns;
                  };

            // The frame, and the normal it carries a tangent-space normal to.
            const osg::Vec3f across(1.0f, 0.0f, 0.0f);
            const osg::Vec3f bitangent = facing ^ across;
            const auto carried = [&](const osg::Vec3f& painted) {
                osg::Vec3f mapped = across * painted.x() + bitangent * painted.y() + facing * painted.z();
                mapped.normalize();
                return mapped * 0.5f + osg::Vec3f(0.5f, 0.5f, 0.5f);
            };
            const osg::Vec3f leaning(
                2.0f * 191.0f / 255.0f - 1.0f, 2.0f * 128.0f / 255.0f - 1.0f, 2.0f * 221.0f / 255.0f - 1.0f);
            const float second = 0.484375f;
            const float rough = 64.0f / 255.0f;

            const std::array stackNormal = render(SurfaceView::Normal, false);
            const std::array<osg::Vec3f, 3> wantedNormal{ carried(leaning),
                carried(leaning * (1.0f - second) + osg::Vec3f(0.0f, 0.0f, 1.0f) * second),
                carried(osg::Vec3f(0.0f, 0.0f, 1.0f)) };
            for (std::size_t at = 0; at < 3; ++at)
                for (std::int32_t axis = 0; axis < 3; ++axis)
                    EXPECT_NEAR(stackNormal[at][axis], wantedNormal[at][axis], 1e-5f)
                        << "column " << at << " axis " << axis;

            const std::array stackRough = render(SurfaceView::Roughness, false);
            EXPECT_EQ(stackRough[0].x(), 1.0f) << "a Lambert layer alone keeps the Lambert surface's roughness";
            EXPECT_NEAR(stackRough[1].x(), (1.0f - second) + second * rough, 1e-6f);
            EXPECT_NEAR(stackRough[2].x(), rough, 1e-6f);

            const std::array stackSpecular = render(SurfaceView::Specular, false);
            EXPECT_EQ(stackSpecular[0].x(), 0.0f) << "a Lambert layer alone reflects nothing";
            EXPECT_NEAR(stackSpecular[1].x(), Shaders::DIELECTRIC_F0 * second, 1e-7f);
            EXPECT_NEAR(stackSpecular[2].x(), Shaders::DIELECTRIC_F0, 1e-7f);

            const std::array flatNormal = render(SurfaceView::Normal, true);
            const std::array flatRough = render(SurfaceView::Roughness, true);
            const std::array flatSpecular = render(SurfaceView::Specular, true);
            for (std::size_t at = 0; at < 3; ++at)
            {
                for (std::int32_t axis = 0; axis < 3; ++axis)
                    EXPECT_NEAR(flatNormal[at][axis], carried(osg::Vec3f(0.0f, 0.0f, 1.0f))[axis], 1e-6f)
                        << "flattened column " << at << " axis " << axis;
                EXPECT_EQ(flatRough[at].x(), 64.0f / 255.0f) << "flattened column " << at;
                EXPECT_NEAR(flatSpecular[at].x(), Shaders::DIELECTRIC_F0 * 128.0f / 255.0f, 1e-7f)
                    << "flattened column " << at;
            }

            const osg::Vec3f cardNormal = facing * 0.5f + osg::Vec3f(0.5f, 0.5f, 0.5f);
            const std::array noRelief = render(SurfaceView::Normal, false, TextureIndex(1));
            const std::array unauthoredSpecular = render(SurfaceView::Specular, false, TextureIndex(2));
            const std::array unauthoredRough = render(SurfaceView::Roughness, false, TextureIndex(2));
            const std::array noGlossSpecular = render(SurfaceView::Specular, true, TextureIndex(3));
            const std::array noGlossRough = render(SurfaceView::Roughness, true, TextureIndex(3));
            for (std::size_t at = 0; at < 3; ++at)
            {
                EXPECT_EQ(noRelief[at], cardNormal) << "a normal map that stands in, column " << at;
                EXPECT_EQ(unauthoredSpecular[at].x(), 0.0f) << "an authored texture that stands in, column " << at;
                EXPECT_EQ(unauthoredRough[at].x(), 1.0f) << "an authored texture that stands in, column " << at;
                EXPECT_EQ(noGlossSpecular[at].x(), 0.0f) << "a gloss that stands in, column " << at;
                EXPECT_EQ(noGlossRough[at].x(), 1.0f) << "a gloss that stands in, column " << at;
            }
        }

        /// **On a slope the layers' frame stays unit**: a map tilts the normal as far across the
        /// slope as along it. The card's normals lean to `N = (0.6, -0.8, 0)`, a slope down x, so
        /// the tangent is x less its part along N, `(0.64, 0.48, 0) / 0.8 = (0.8, 0.6, 0)`, and the
        /// bitangent `cross(N, T) = (0, 0, 1)`. A map of `(128, 191, 221)` leans across the slope,
        /// the tangent-space `(0.003922, 0.498039, 0.733333)`. With `terrain.vert`'s bitangent
        /// `cross(N, x) = (0, 0, 0.8)` the lean would come out four fifths as far.
        TEST_F(RtxVisibilityTest, onASlopeTheLayersFrameStaysUnit)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 32;
            constexpr std::array<std::uint8_t, 4> sRed{ 255, 0, 0, 255 };
            constexpr std::array<std::uint8_t, 4> sAcross{ 128, 191, 221, 255 };
            const std::array<TextureData, 2> textures{ describeTexel(sRed, TextureIndex(0)),
                describeTexel(sAcross, TextureIndex(1)) };

            const osg::Vec3f leaning(0.6f, -0.8f, 0.0f);
            const std::array normals{ leaning, leaning, leaning, leaning };
            constexpr std::array<float, 2> everywhere{ 1.0f, 1.0f };

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(scene,
                MeshArrays{
                    .mPositions = cardAt(0.0f), .mNormals = normals, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            scene.textures().add(VFS::Path::NormalizedView("red.dds"));
            scene.textures().add(VFS::Path::NormalizedView("red_nh.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
            std::array layers{ Testing::layerOf(TextureIndex(0), scene.materials().addMask(everywhere), 2, 1) };
            layers[0].mNormal = 1;
            Material material;
            material.mKind = MaterialKind::Terrain;
            material.mLayers = scene.materials().addLayers(layers);
            material.mLayersMapped = true;
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = scene.addMaterial(material) });

            const Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
            const Frame frame = shoot(scene, textures, camera, size, Shot{ .mShow = SurfaceView::Normal });
            const std::size_t value = (std::size_t{ size / 2 } * size + size / 2) * 4;
            const osg::Vec3f shown(frame.at(value), frame.at(value + 1), frame.at(value + 2));

            const osg::Vec3f painted(
                2.0f * 128.0f / 255.0f - 1.0f, 2.0f * 191.0f / 255.0f - 1.0f, 2.0f * 221.0f / 255.0f - 1.0f);
            // The frame of the normal as the mesh stores it (`Shaders::packNormal`), whose steps move
            // it by up to 1.3e-4, five times the tolerance's worth of the picture.
            const osg::Vec3f stored = Shaders::unpackNormal(Shaders::packNormal(leaning));
            osg::Vec3f tangent = osg::Vec3f(1.0f, 0.0f, 0.0f) - stored * stored.x();
            tangent.normalize();
            const osg::Vec3f bitangent = stored ^ tangent;
            osg::Vec3f mapped = tangent * painted.x() + bitangent * painted.y() + stored * painted.z();
            mapped.normalize();
            const osg::Vec3f wanted = mapped * 0.5f + osg::Vec3f(0.5f, 0.5f, 0.5f);
            for (std::int32_t axis = 0; axis < 3; ++axis)
                EXPECT_NEAR(shown[axis], wanted[axis], 1e-5f) << "axis " << axis;
        }

        /// A ramp of 256 texels square whose byte is its column, which reads `(256 u - 0.5) / 255` between
        /// texel centres: what a parallax test reads the texel the eye sees off.
        Testing::TestTexture paintRamp()
        {
            constexpr std::uint32_t extent = 256;
            std::vector<std::uint8_t> ramp(std::size_t{ extent } * extent * 4);
            for (std::uint32_t row = 0; row < extent; ++row)
                for (std::uint32_t column = 0; column < extent; ++column)
                {
                    const std::size_t at = (std::size_t{ row } * extent + column) * 4;
                    const auto value = static_cast<std::uint8_t>(column);
                    ramp[at] = value;
                    ramp[at + 1] = value;
                    ramp[at + 2] = value;
                    ramp[at + 3] = 255;
                }
            Testing::TestTexture albedo;
            Testing::paintFlat(albedo, extent, ramp, "ramp");
            return albedo;
        }

        /// A normal map 256 texels square, flat, whose height is 255 in the columns under 125 and nought in
        /// the rest: a plateau whose edge falls from one at `u = 124.5 / 256` to nought at `125.5 / 256`.
        Testing::TestTexture paintPlateau()
        {
            constexpr std::uint32_t extent = 256;
            std::vector<std::uint8_t> plateau(std::size_t{ extent } * extent * 4);
            for (std::uint32_t row = 0; row < extent; ++row)
                for (std::uint32_t column = 0; column < extent; ++column)
                {
                    const std::size_t at = (std::size_t{ row } * extent + column) * 4;
                    plateau[at] = 128;
                    plateau[at + 1] = 128;
                    plateau[at + 2] = 255;
                    plateau[at + 3] = column < 125 ? 255 : 0;
                }
            Testing::TestTexture heights;
            Testing::paintFlat(heights, extent, plateau, "plateau");
            return heights;
        }

        /// What `RtxReliefTest::plateauShown` shoots: the eye, the relief, the channel the centre pixel is read
        /// off, the way to the sun, and the tangent and the normal the mesh carries at every corner, along the
        /// sheet's `u` and square to the wall unless named.
        struct PlateauShot
        {
            osg::Vec3f mEye;
            std::optional<AlphaRange> mRelief;
            SurfaceView mView = SurfaceView::Albedo;
            osg::Vec3f mToSun = osg::Vec3f(0.0f, -1.0f, 0.0f);

            /// A lamp that lights the wall in the sun's place, where it stands.
            std::optional<osg::Vec3f> mLamp = std::nullopt;

            osg::Vec4f mTangent = osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f);
            osg::Vec3f mNormal = osg::Vec3f(0.0f, -1.0f, 0.0f);
        };

        /// The parallax tests over a plateau (`paintPlateau`).
        class RtxReliefTest : public RtxVisibilityTest
        {
        protected:
            /// The ramp of `paintRamp` on the wall of the parallax tests, its normal map `paintPlateau`'s, as
            /// `shot` names it, lit by its sun in a black sky with no bounce: the centre pixel's channel.
            float plateauShown(const PlateauShot& shot)
            {
                constexpr std::uint32_t size = 65;
                const Testing::TestTexture albedo = paintRamp();
                const Testing::TestTexture heights = paintPlateau();
                const std::array normals{ shot.mNormal, shot.mNormal, shot.mNormal, shot.mNormal };
                const std::array tangents{ shot.mTangent, shot.mTangent, shot.mTangent, shot.mTangent };

                std::array<TextureData, 2> textures{ albedo.mData, heights.mData };
                textures[0].mSlot = TextureIndex(0);
                textures[1].mSlot = TextureIndex(1);

                SceneIdentities identities;
                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mNormals = normals,
                        .mTexCoords = sQuadUv,
                        .mTangents = tangents,
                        .mIndices = sQuadIndices });
                Material material;
                material.mDiffuse = scene.textures().add(VFS::Path::NormalizedView("ramp.dds"));
                material.mNormal = scene.textures().add(
                    VFS::Path::NormalizedView("plateau_nh.dds"), TextureWrap::Repeat, TextureEncoding::Normal);
                material.mRelief = shot.mRelief;
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = scene.addMaterial(material) });
                if (shot.mLamp)
                    scene.addLight(Light{
                        .mPosition = *shot.mLamp,
                        .mIntensity = osg::Vec3f(4000.0f, 4000.0f, 4000.0f),
                        .mReach = 500.0f,
                    });

                Shaders::VisibilityConstants camera
                    = Testing::makeCamera(shot.mEye, osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                const float sun = shot.mLamp ? 0.0f : 2.0f;
                camera.mSun = Shaders::sunSource(shot.mToSun, osg::Vec3f(sun, sun, sun));
                camera.mSkyHorizon = osg::Vec3f();
                camera.mSkyZenith = osg::Vec3f();
                const Frame frame
                    = shoot(scene, textures, camera, size, Shot{ .mIndirect = false, .mShow = shot.mView });
                EXPECT_GT(frame.mHits, 0u);
                return frame.at(centreValueOf(size));
            }

            /// The same wall as ground, the ramp in every layer of its stack: `paintPlateau`'s map on a layer of
            /// its own, the whole stack's where `share` is one and that share of it with a layer of no height
            /// beside it otherwise. The centre pixel's albedo from `eye`.
            float groundShown(const osg::Vec3f& eye, float share)
            {
                SceneIdentities identities;
                constexpr std::uint32_t size = 65;
                const Testing::TestTexture albedo = paintRamp();
                const Testing::TestTexture heights = paintPlateau();
                const osg::Vec3f facing(0.0f, -1.0f, 0.0f);
                const std::array normals{ facing, facing, facing, facing };

                std::array<TextureData, 2> textures{ albedo.mData, heights.mData };
                textures[0].mSlot = TextureIndex(0);
                textures[1].mSlot = TextureIndex(1);

                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mNormals = normals,
                        .mTexCoords = sQuadUv,
                        .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("ramp.dds"));
                const TextureIndex normalMap = scene.textures().add(
                    VFS::Path::NormalizedView("plateau_nh.dds"), TextureWrap::Repeat, TextureEncoding::Normal);

                const std::array<float, 2> shown{ share, share };
                const std::array<float, 2> rest{ 1.0f - share, 1.0f - share };
                std::vector<MaterialLayer> layers{ Testing::layerOf(diffuse, scene.materials().addMask(shown), 2, 1) };
                layers[0].mNormal = normalMap.at();
                layers[0].mFlags = Shaders::LAYER_PARALLAX;
                if (share < 1.0f)
                    layers.push_back(Testing::layerOf(diffuse, scene.materials().addMask(rest), 2, 1));

                Material material;
                material.mKind = MaterialKind::Terrain;
                material.mLayers = scene.materials().addLayers(layers);
                material.mLayersMapped = true;
                material.mRelief = AlphaRange{ .mLow = 0, .mHigh = 255 };
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = scene.addMaterial(material) });

                const Shaders::VisibilityConstants camera
                    = Testing::makeCamera(eye, osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);
                const Frame frame
                    = shoot(scene, textures, camera, size, Shot{ .mIndirect = false, .mShow = SurfaceView::Albedo });
                EXPECT_GT(frame.mHits, 0u);
                return frame.at(centreValueOf(size));
            }

            /// The distance the centre pixel's surface was measured at in the frame `plateauShown` last shot,
            /// as the denoiser and the motion read it (`Channel::Surface`).
            float shownDistance()
            {
                std::vector<float> surface;
                mProbe.readChannel(Channel::Surface, surface);
                return Shaders::surfaceDistance(surface[centreOf(65) * 2 + 1]);
            }
        };

        /// **Parallax shifts the sheet toward the eye by the height the normal map carries**, as the
        /// rasterizer's `parallax.glsl` does, for a surface and for a ground layer alike: `eye.xy *
        /// (height * 0.04 - 0.02)`, the eye in the tangent frame.
        ///
        /// The wall faces -y with the tangent `(1, 0, 0)`, so the bitangent `cross(N, T)` is
        /// `(0, 0, 1)` — for the surface off the mesh's tangents, for the layer off `terrain.vert`'s
        /// x — and the eye at `(100, -100, 0)` sees the middle of it along `(1, -1, 0) / √2`, which is
        /// `(0.70711, 0, 0.70711)` in that frame. A height of 255 shifts `u` by `0.70711 * 0.02 =
        /// 0.014142` and a height of nought by as much the other way. The albedo is a ramp of 256
        /// texels whose byte is its column, which reads `(256 u - 0.5) / 255` between texel centres,
        /// so the shift is the albedo moved by `256 / 255` of it; the painted light is left in.
        ///
        /// A normal map that stands in shifts nothing, and neither does a surface not flagged.
        TEST_F(RtxVisibilityTest, parallaxShiftsTheSheetTowardTheEyeByTheNormalMapsHeight)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 33;
            constexpr std::size_t centre = centreValueOf(size);
            const Testing::TestTexture albedo = paintRamp();

            const osg::Vec3f facing(0.0f, -1.0f, 0.0f);
            const osg::Vec4f tangent(1.0f, 0.0f, 0.0f, 1.0f);
            const std::array normals{ facing, facing, facing, facing };
            const std::array tangents{ tangent, tangent, tangent, tangent };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(100.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            const auto shown = [&](bool ground, std::uint8_t height, bool flagged, bool standsIn = false) {
                const std::array<std::uint8_t, 4> heightTexel{ 128, 128, 255, height };
                std::array<TextureData, 2> textures{ albedo.mData, describeTexel(heightTexel, TextureIndex(1)) };
                textures[0].mSlot = TextureIndex(0);
                if (standsIn)
                    textures[1].mSource = TextureSource::StandIn;

                SceneDesc scene(identities);
                const MeshIndex mesh = Testing::addMesh(scene,
                    MeshArrays{ .mPositions = sWallQuad,
                        .mNormals = normals,
                        .mTexCoords = sQuadUv,
                        .mTangents = tangents,
                        .mIndices = sQuadIndices });
                const TextureIndex diffuse = scene.textures().add(VFS::Path::NormalizedView("ramp.dds"));
                const TextureIndex normalMap = scene.textures().add(
                    VFS::Path::NormalizedView("ramp_nh.dds"), TextureWrap::Repeat, TextureEncoding::Normal);

                Material material;
                if (ground)
                {
                    std::array layers{ Testing::layerOf(diffuse) };
                    layers[0].mNormal = normalMap.at();
                    layers[0].mFlags = flagged ? Shaders::LAYER_PARALLAX : 0u;
                    material.mKind = MaterialKind::Terrain;
                    material.mLayers = scene.materials().addLayers(layers);
                    material.mLayersMapped = true;
                }
                else
                {
                    material.mDiffuse = diffuse;
                    material.mNormal = normalMap;
                    if (flagged)
                        material.mRelief = Rtx::AlphaRange{ .mLow = height, .mHigh = height };
                }
                scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = scene.addMaterial(material) });

                const Frame frame = shoot(scene, textures, camera, size, Shot{ .mShow = SurfaceView::Albedo });
                EXPECT_GT(frame.mHits, 0u);
                return frame.at(centre);
            };

            const float shift = 256.0f / 255.0f * std::sqrt(0.5f) * 0.02f;
            for (const bool ground : { false, true })
            {
                const char* what = ground ? "a ground layer" : "a surface";
                const float still = shown(ground, 255, false);
                EXPECT_NEAR(shown(ground, 255, true) - still, shift, 5.0e-5f) << what << " at its full height";
                EXPECT_NEAR(shown(ground, 0, true) - still, -shift, 5.0e-5f) << what << " at no height";
                EXPECT_EQ(shown(ground, 255, true, true), still) << what << " whose normal map stands in";
            }
        }

        /// **A relief that spans more than one height is marched** (`reliefToward`): the eye's ray walks
        /// down through it and stops at the first height it meets, so a step hides what stands behind it.
        ///
        /// The wall of `parallaxShiftsTheSheetTowardTheEyeByTheNormalMapsHeight`, its ramp and its frame,
        /// seen closer, from `(40, -40, 0)`: the centre pixel meets it at `u = 0.5` along
        /// `(0.70711, 0, 0.70711)` in the map's frame, and its footprint there is under a texel, so the
        /// march reads level nought. The map is 256 texels square, its columns under 125 at 255 and the
        /// rest at nought: a plateau on the far side of the hit, whose edge falls from one at
        /// `u = 124.5 / 256` to nought at `125.5 / 256`. Over the bounds nought to 255 the relief is 0.04
        /// deep, which the ray crosses over 0.04 of the side, 10.24 texels: eleven steps of
        /// `0.04 / 11 = 0.0036364` down from the elevation 0.02, the ray standing over `u = 0.5 + z`. Step
        /// eight stands at `z = -0.0090909`, over nought and 0.0109091 above it; step nine at
        /// `z = -0.0127273`, `u = 0.4872727`, on the edge at `256 (0.4902344 - 0.4872727) = 0.7582`, which
        /// is `0.04 * 0.7582 - 0.02 = 0.0103273` high and 0.0230546 over the step. The line between the two
        /// meets the relief at `-0.0127273 + 0.0036364 * 0.0230546 / (0.0109091 + 0.0230546) = -0.0102590`:
        /// the eye sees `u = 0.4897410`, the plateau's edge, where the shift reads the height under the hit,
        /// nought, and lands at `0.5 - 0.02 * 0.70711 = 0.4858579`, on the plateau the edge hides. The
        /// ramp's albedo moves by `256 / 255` of either.
        ///
        /// **A cone too wide to tell one texel of the crossing is the shift to the bit**: from
        /// `(1000, -1000, 0)` a pixel spans some twenty texels, and the march takes no step.
        ///
        /// **The relief is marched along the sheet and not along the mesh's tangents** (`ReliefFrame`): a mesh
        /// whose tangents run up the wall, along the sheet's `v`, sees the same plateau's edge. Marched in the
        /// frame those tangents lay, the eye leaned along `v` alone, `(0, -0.70711, 0.70711)`, and the ramp,
        /// which runs along `u`, read the hit unshifted.
        ///
        /// **And up the shading normal by a height over the wall's plane**: normals leaning `(0.6, -0.8, 0)` carry
        /// the wall's `-y` to `-y / 0.8`, so the eye's rise is `0.70711 * 1.25 = 0.88388`, and `u` less the normal's
        /// share of it, 0.6, along that up is `(1, 0.75, 0)`, so its lean is `0.70711 - 0.75 * 0.70711 = 0.17678`:
        /// 0.2 of `u` a height. The relief crosses `0.2 * 0.04 * 256 = 2.048` texels, three steps of 0.0133333 from
        /// 0.02 at `u` 0.504, 0.5013333, 0.4986667 and 0.496, all over the foot, the last on it: the eye sees the foot
        /// at `u = 0.5 - 0.2 * 0.02 = 0.496`. Marched up the normal alone, as the frame of the tangents was, the eye
        /// rose 0.98995 and leaned 0.70711, and its march ran onto the plateau.
        ///
        /// **And the stages after the trace light the texel the trace showed** (`STAGE_RELIEF`): the direct
        /// stage resolves the solid off the stored hit and the stored march, so the sun's light over the
        /// albedo the eye sees is the same where the relief is marched as where it is shifted. A stored
        /// march of nought lit the unshifted texel, 0.650 of the albedo against 0.637.
        TEST_F(RtxReliefTest, aReliefIsMarchedSoAStepHidesWhatStandsBehindIt)
        {
            const osg::Vec3f near(40.0f, -40.0f, 0.0f);
            const AlphaRange spanned{ .mLow = 0, .mHigh = 255 };
            const AlphaRange flat{ .mLow = 0, .mHigh = 0 };
            const float unshifted = plateauShown({ .mEye = near, .mRelief = std::nullopt });
            EXPECT_NEAR(unshifted, (128.0f - 0.5f) / 255.0f, 1.0e-4f) << "the hit, unshifted";

            const float marched = plateauShown({ .mEye = near, .mRelief = spanned });
            EXPECT_NEAR(marched - unshifted, 256.0f / 255.0f * -0.0102590f, 3.0e-4f) << "the plateau's edge";
            const float shifted = plateauShown({ .mEye = near, .mRelief = flat });
            EXPECT_NEAR(shifted - unshifted, 256.0f / 255.0f * -0.0141421f, 1.0e-4f) << "the shift's one step";

            const osg::Vec3f far(1000.0f, -1000.0f, 0.0f);
            EXPECT_EQ(plateauShown({ .mEye = far, .mRelief = spanned }), plateauShown({ .mEye = far, .mRelief = flat }))
                << "a cone too wide for the march";

            const float upTheWall
                = plateauShown({ .mEye = near, .mRelief = spanned, .mTangent = osg::Vec4f(0.0f, 0.0f, 1.0f, 1.0f) });
            EXPECT_NEAR(upTheWall - unshifted, 256.0f / 255.0f * -0.0102590f, 3.0e-4f) << "tangents up the wall";
            const float leaning
                = plateauShown({ .mEye = near, .mRelief = spanned, .mNormal = osg::Vec3f(0.6f, -0.8f, 0.0f) });
            EXPECT_NEAR(leaning - unshifted, 256.0f / 255.0f * -0.004f, 3.0e-4f) << "normals leaning off the wall";

            const float marchedLit = plateauShown({ .mEye = near, .mRelief = spanned, .mView = SurfaceView::Shaded });
            const float shiftedLit = plateauShown({ .mEye = near, .mRelief = flat, .mView = SurfaceView::Shaded });
            ASSERT_GT(shiftedLit, 0.0f);
            EXPECT_NEAR(marchedLit / marched, shiftedLit / shifted, 1.0e-3f * shiftedLit / shifted)
                << "the direct stage lit another texel than the trace showed";
        }

        /// **A relief shadows its own texels from the sun** (`reliefLit`): the plateau of
        /// `aReliefIsMarchedSoAStepHidesWhatStandsBehindIt` seen square from `(0, -40, 0)`, so the eye sees its
        /// foot at `u = 0.5` with no shift, nought high, at the elevation -0.02.
        ///
        /// A sun 45 degrees over the wall from the plateau's side, toward `(-0.70711, -0.70711, 0)`, is
        /// `(-0.70711, 0, 0.70711)` in the relief's frame: its ray leaves the foot rising as fast as it goes, over
        /// 0.04 of height and of `u`, 10.24 texels, in eleven steps of 0.0036364. Step three stands at
        /// `u = 0.4890909` on the plateau's edge, 0.2933 high, `0.04 * 0.2933 - 0.02 = -0.0082677` against the
        /// ray's -0.0090909, over it by `0.0008232 * 0.70711 = 0.0005821` across the ray: the cone there is
        /// narrower than the narrowest width, a texel, `1 / 256`, so it takes `0.0005821 / (2 / 256) = 0.0745`.
        /// Step four stands on the plateau at 0.02, over the ray's -0.0054545 by `0.0254545 * 0.70711 =
        /// 0.0179990`, more than twice the width: the sun is gone, and the foot stands in the black of a sky
        /// with no light but the sun's.
        ///
        /// **A sun from the other side, and one square to the wall, light the foot as a wall with no relief**:
        /// the ray from the low side passes over flat ground, which takes nothing, and the square one crosses
        /// no texel sideways.
        TEST_F(RtxReliefTest, aReliefShadowsItsOwnTexelsFromTheSun)
        {
            const osg::Vec3f square(0.0f, -40.0f, 0.0f);
            const AlphaRange spanned{ .mLow = 0, .mHigh = 255 };
            const float rootHalf = std::sqrt(0.5f);
            const osg::Vec3f fromPlateau(-rootHalf, -rootHalf, 0.0f);
            const osg::Vec3f fromFoot(rootHalf, -rootHalf, 0.0f);
            const osg::Vec3f fromFront(0.0f, -1.0f, 0.0f);

            const auto lit = [&](std::optional<AlphaRange> relief, const osg::Vec3f& toSun) {
                return plateauShown(
                    { .mEye = square, .mRelief = relief, .mView = SurfaceView::Shaded, .mToSun = toSun });
            };
            ASSERT_GT(lit(std::nullopt, fromPlateau), 0.0f) << "the sun lights the wall with no relief";
            EXPECT_EQ(lit(spanned, fromPlateau), 0.0f) << "the plateau stands between the foot and the sun";
            EXPECT_EQ(lit(spanned, fromFoot), lit(std::nullopt, fromFoot)) << "the sun over flat ground";
            EXPECT_EQ(lit(spanned, fromFront), lit(std::nullopt, fromFront)) << "the sun square to the wall";

            // **And from a lamp, by the same march**: one where the sun stood, a hundred units up each way, whose
            // disc is narrower than a texel there as the sun's is.
            const auto lamplit = [&](std::optional<AlphaRange> relief, const osg::Vec3f& toLamp) {
                return plateauShown({ .mEye = square,
                    .mRelief = relief,
                    .mView = SurfaceView::Shaded,
                    .mLamp = toLamp * (100.0f / rootHalf) });
            };
            ASSERT_GT(lamplit(std::nullopt, fromPlateau), 0.0f) << "the lamp lights the wall with no relief";
            EXPECT_EQ(lamplit(spanned, fromPlateau), 0.0f) << "the plateau stands between the foot and the lamp";
            EXPECT_EQ(lamplit(spanned, fromFoot), lamplit(std::nullopt, fromFoot)) << "the lamp over flat ground";
        }

        /// **A ground stack's relief is marched through the heights its layers show, summed by their shares**,
        /// and every layer is read where the march stood. Whole, the plateau's layer is the surface of
        /// `aReliefIsMarchedSoAStepHidesWhatStandsBehindIt`, whose march meets its edge at `u = 0.4897410`: the
        /// relief's frame is the sheet's, the chunk's as the surface's. At half beside a layer
        /// of no height, the stack stands at `0.5 h + 0.25`, from 0.25 at the foot to 0.75 on the plateau:
        /// elevations -0.01 and 0.01, within the bounds nought to one. The same eleven steps down from 0.02:
        /// step eight, `z = -0.0090909` over the foot at -0.01, is 0.0009091 above it; step nine,
        /// `z = -0.0127273` at `u = 0.4872727`, stands over the edge's 0.7582, a stack of 0.6291 at 0.0051640,
        /// 0.0178913 under it. The line between them meets the stack at
        /// `-0.0127273 + 0.0036364 * 0.0178913 / (0.0009091 + 0.0178913) = -0.0092667`: `u = 0.4907333`.
        TEST_F(RtxReliefTest, aGroundStacksReliefIsMarchedThroughItsLayersSummedHeights)
        {
            const osg::Vec3f near(40.0f, -40.0f, 0.0f);
            const float unshifted = (128.0f - 0.5f) / 255.0f;
            EXPECT_NEAR(groundShown(near, 1.0f) - unshifted, 256.0f / 255.0f * -0.0102590f, 3.0e-4f) << "whole";
            EXPECT_NEAR(groundShown(near, 0.5f) - unshifted, 256.0f / 255.0f * -0.0092667f, 3.0e-4f) << "half";
        }

        /// **The eye's distance and motion are measured to the texel the march shows**, which moves with its
        /// own parallax, and not to the triangle (`Surface::mReliefMarched`). From `(40, -40, 0)` the wall stands
        /// `40 sqrt(2) = 56.5685` along the centre pixel's ray, and the march of
        /// `aReliefIsMarchedSoAStepHidesWhatStandsBehindIt` meets the plateau's edge at the elevation
        /// -0.0102590, `0.0102590 / 0.70711 = 0.0145084` of the texture along the ray past the wall, whose
        /// texture is 400 units a side: `5.8034` units. **The shift stands its texel at no depth**, as a tuple
        /// with no relief does, so a relief bounded flat is measured at the wall.
        TEST_F(RtxReliefTest, theEyesDistanceIsMeasuredToTheTexelTheMarchShows)
        {
            const osg::Vec3f near(40.0f, -40.0f, 0.0f);
            plateauShown({ .mEye = near, .mRelief = std::nullopt });
            EXPECT_NEAR(shownDistance(), 56.5685f, 1.0e-3f) << "the wall";
            plateauShown({ .mEye = near, .mRelief = AlphaRange{ .mLow = 0, .mHigh = 255 } });
            EXPECT_NEAR(shownDistance(), 56.5685f + 5.8034f, 0.05f) << "the plateau's edge";
            plateauShown({ .mEye = near, .mRelief = AlphaRange{ .mLow = 0, .mHigh = 0 } });
            EXPECT_NEAR(shownDistance(), 56.5685f, 1.0e-3f) << "the shift";
        }

        /// A chunk flattened on the device is the ground its stack sums, whichever way it arrived.
        ///
        /// Two solid layers at constant weights, a quarter of red and three quarters of green, so
        /// the composite is one colour at every level and the trace's choice of level cannot
        /// enter: the stack gives (0.25, 0.75) linear, encoded 1.055 * 0.25^(1/2.4) - 0.055 =
        /// 0.53711, or 137, and 1.055 * 0.75^(1/2.4) - 0.055 = 0.88083, or 225. What the bake
        /// sums, and at which level, is `RtxGroundCompositePassTest`'s; this is that a chunk
        /// given its slot draws the composite and not its stack, by both roads a composite
        /// arrives on — a world built from nothing, whose bake is the build's own batch, and an
        /// arrival into a standing world, whose bake is the placement after it — a placement that
        /// records nothing else, because the world stands still, and is submitted for the bake.
        ///
        /// **A composite that stands in is summed from the stack**, which is still the scene's: the
        /// composites give way first where the device runs out of room, and the stand-in's grey would
        /// be the whole chunk.
        TEST_F(RtxVisibilityTest, aFlattenedChunkDrawsItsCompositeHoweverItArrived)
        {
            SceneIdentities identities;
            constexpr std::uint32_t size = 64;

            const std::array<std::uint8_t, 4> redTexel{ 255, 0, 0, 255 };
            const std::array<std::uint8_t, 4> greenTexel{ 0, 255, 0, 255 };
            const std::array positions = cardAt(0.0f);
            constexpr std::array<float, 1> quarter{ 0.25f };
            constexpr std::array<float, 1> threeQuarters{ 0.75f };

            Shaders::VisibilityConstants camera = Testing::makeCamera(
                osg::Vec3f(0.0f, -100.0f, 0.0f), osg::Vec3f(0.0f, 0.0f, 0.0f), 60.0f, size, size, 10000.0f);

            SceneDesc scene(identities);
            const MeshIndex mesh = Testing::addMesh(
                scene, MeshArrays{ .mPositions = positions, .mTexCoords = sQuadUv, .mIndices = sQuadIndices });
            scene.textures().add(VFS::Path::NormalizedView("red.dds"));
            scene.textures().add(VFS::Path::NormalizedView("green.dds"));

            const std::array layers{
                Testing::layerOf(TextureIndex(0), scene.materials().addMask(quarter), 1, 1),
                Testing::layerOf(TextureIndex(1), scene.materials().addMask(threeQuarters), 1, 1),
            };

            Material material;
            material.mKind = MaterialKind::Terrain;
            material.mLayers = scene.materials().addLayers(layers);
            const MaterialIndex chunk = scene.addMaterial(material);
            scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = chunk });

            const auto everyPixelIs = [&](const Frame& drawn, const char* road) {
                ASSERT_EQ(drawn.mRadiance.size(), std::size_t{ size } * size * 4) << road;
                for (std::size_t at = 0; at < drawn.mRadiance.size(); at += 4 * 61)
                {
                    EXPECT_NEAR(std::int32_t{ drawn.byte(at) }, 137, 1) << road << " at pixel " << at / 4;
                    EXPECT_NEAR(std::int32_t{ drawn.byte(at + 1) }, 225, 1) << road << " at pixel " << at / 4;
                    EXPECT_EQ(std::int32_t{ drawn.byte(at + 2) }, 0) << road << " at pixel " << at / 4;
                }
            };

            const std::array<TextureData, 2> stackTextures{ describeTexel(redTexel), describeTexel(greenTexel) };
            Frame frame;
            frame = shoot(scene, stackTextures, camera, size, Shot{ .mShow = SurfaceView::Albedo });
            EXPECT_EQ(frame.mHits, size * size);
            everyPixelIs(frame, "the stack");

            // Two more frames with the placement ended after each, as the uploader ends it, so
            // both copies of the tables are written and owe nothing — the instance settles into
            // the other copy on the first, and that write is owed back to the first copy on the
            // second. The placement below then owes nothing but the bake: a world that stands
            // still records no refit and no top level, and the bake has to be reason enough to
            // submit it.
            for (std::int32_t pass = 0; pass < 2; ++pass)
            {
                scene.placements().advance();
                Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
                mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });
                ASSERT_TRUE(mRenderer.finishFrame().has_value());
            }
            scene.placements().advance();

            // The chunk asks and is given its slot, as `CompositeQueue::advance` gives it: the
            // material rewritten in place, and the slot described as the builder describes a
            // composite — which chunk it is the ground of, and no bytes.
            Material flattened = material;
            flattened.mFlatten = GroundFlattening::Every;
            flattened.mDiffuse = scene.textures().addGround(chunk, GroundMap::Albedo);
            scene.setMaterial(chunk, flattened);
            const TextureData composite{
                .mSlot = flattened.mDiffuse,
                .mSource = TextureSource::GroundComposite,
                .mFrom = chunk,
                .mFormat = TextureFormat::Bc7Srgb,
            };

            // Into the standing world: the arrival stands the composite empty, and the placement
            // after it bakes it. **Stood twice over before that placement, it is two sums into the one that stands**
            // (`TextureArray::bakeComposites`), the picture and the bytes one composite's.
            const std::array<TextureData, 2> twice{ composite, composite };
            Testing::standerOf(mRenderer).extendScene(Rtx::SceneSlot::world(), scene, twice);
            Testing::standerOf(mRenderer).placeScene(mRenderer, Rtx::SceneSlot::world(), scene);
            mProbe.traceFrame(camera, FrameOptions{ .mShow = SurfaceView::Albedo });
            ASSERT_TRUE(mRenderer.finishFrame().has_value());
            frame = readFrame(size);
            everyPixelIs(frame, "arrived into a standing world");

            // **And the ground's bytes are the composite and what made it, once**: the composite at what the device
            // prices its image, the albedo's canvas, a chain of 349525 texels at four bytes, 1398100; and the blocks,
            // 349552. No gloss arrived, so no gloss canvas was made.
            constexpr std::uint32_t extent = Shaders::GROUND_COMPOSITE_EXTENT;
            const std::optional<ContentPrice> compositePrice
                = mRenderer.priceImage(ImageShape{ .mSource = TextureSource::GroundComposite,
                    .mFormat = TextureFormat::Bc7Srgb,
                    .mWidth = extent,
                    .mHeight = extent,
                    .mLevels = static_cast<std::uint8_t>(levelsTo1x1(extent, extent)) });
            ASSERT_TRUE(compositePrice.has_value());
            EXPECT_EQ(mRenderer.getSceneStats().mTextureBytesBySource.mGroundComposites,
                compositePrice->mBytes + 1398100u + 349552u);
            EXPECT_EQ(mRenderer.getSceneStats().mTextureBytesBySource.mGroundGloss, 0u);

            // And from nothing, where there is no placement before the first trace.
            const std::array<TextureData, 3> flattenedTextures{ describeTexel(redTexel), describeTexel(greenTexel),
                composite };
            frame = shoot(scene, flattenedTextures, camera, size, Shot{ .mShow = SurfaceView::Albedo });
            EXPECT_EQ(frame.mHits, size * size);
            everyPixelIs(frame, "built from nothing");

            TextureData standingIn = composite;
            standingIn.mSource = TextureSource::StandIn;
            const std::array<TextureData, 3> standInTextures{ describeTexel(redTexel), describeTexel(greenTexel),
                standingIn };
            frame = shoot(scene, standInTextures, camera, size, Shot{ .mShow = SurfaceView::Albedo });
            EXPECT_EQ(frame.mHits, size * size);
            everyPixelIs(frame, "a composite that stands in");
        }
    }
}
