#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

#include <gtest/gtest.h>

#include <osg/Vec4f>

#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <components/rtx/common/holdtier.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/scene/levelasks.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/materialtable.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/textureasks.hpp>
#include <components/rtx/scene/texturetable.hpp>

namespace Rtx
{
    namespace
    {
        /// **The finest ask stands until it is taken back**, whatever stands beside it: two at 3, one at 5, the
        /// finest 3 until both at 3 are taken back, then 5, then none.
        TEST(RtxTextureAsksTest, theFinestAskStandsUntilItIsTakenBack)
        {
            LevelAsks<8> asks;
            EXPECT_FALSE(asks.finest().has_value());

            asks.ask(5);
            asks.ask(3);
            asks.ask(3);
            EXPECT_EQ(asks.finest(), 3u);

            asks.unask(3);
            EXPECT_EQ(asks.finest(), 3u) << "one ask at 3 still stands";
            asks.unask(3);
            EXPECT_EQ(asks.finest(), 5u);
            asks.unask(5);
            EXPECT_TRUE(asks.empty());
        }

        /// **A footprint is rounded to the finer step at each end.** The scale starts at -32: -31.5 rounds down to
        /// -32, step 0, and -31 is step 1; nought is step 32; past the coarsest, 15, every footprint is step 47. Minus
        /// infinity and not a number are the finest.
        TEST(RtxTextureAsksTest, aFootprintIsRoundedToTheFinerStep)
        {
            EXPECT_EQ(footprintStep(-std::numeric_limits<float>::infinity()), 0u);
            EXPECT_EQ(footprintStep(std::numeric_limits<float>::quiet_NaN()), 0u);
            EXPECT_EQ(footprintStep(-40.0f), 0u);
            EXPECT_EQ(footprintStep(-31.5f), 0u);
            EXPECT_EQ(footprintStep(-31.0f), 1u);
            EXPECT_EQ(footprintStep(-0.5f), 31u);
            EXPECT_EQ(footprintStep(0.0f), 32u);
            EXPECT_EQ(footprintStep(15.0f), 47u);
            EXPECT_EQ(footprintStep(100.0f), 47u);
            EXPECT_EQ(footprintStep(std::numeric_limits<float>::infinity()), 47u);
        }

        /// **The level is the step plus the texture's own offset, rounded down and held to its ceiling.** Step 30,
        /// footprint -2, of a 1024-square texture, offset 10: level 8; at an offset of 10.9 still 8. Step 22, -10:
        /// level 0. Step 45, 13, plus 10 is past the fifteenth, held there, and to a ceiling of 5 where one is given.
        /// An offset of minus infinity, a texture read by direction, is level 0 at any step.
        TEST(RtxTextureAsksTest, theLevelIsTheStepPlusTheTexturesOffset)
        {
            EXPECT_EQ(levelAsked(30, 10.0f), 8u);
            EXPECT_EQ(levelAsked(30, 10.9f), 8u);
            EXPECT_EQ(levelAsked(22, 10.0f), 0u);
            EXPECT_EQ(levelAsked(45, 10.0f), 15u);
            EXPECT_EQ(levelAsked(45, 10.0f, 5), 5u);
            EXPECT_EQ(levelAsked(47, -std::numeric_limits<float>::infinity()), 0u);
        }

        /// **A texture is wanted from the finest level its readers ask**, each reader's ask moving with it: a
        /// material asked at a footprint asks each texture it names at that footprint plus the texture's own
        /// offset; a placement the walk stands asks the finest; a material rewritten moves its asks to what it names
        /// now; a holder that reads a texture itself asks level 0; and a texture nothing asks is wanted whole.
        TEST(RtxTextureAsksTest, aTextureIsWantedFromTheFinestLevelItsReadersAsk)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            TextureTable& textures = scene.textures();

            // 1024 square: an offset of 0.5 log2(1024 × 1024) = 10.
            const osg::ref_ptr<osg::Image> large = Testing::makeImage("textures/large.dds", 1024, 1024);
            const osg::ref_ptr<osg::Image> other = Testing::makeImage("textures/other.dds", 1024, 1024);
            const TextureIndex first = textures.add(VFS::Path::NormalizedView("textures/large.dds"), large.get());
            const TextureIndex second = textures.add(VFS::Path::NormalizedView("textures/other.dds"), other.get());
            const TextureIndex sheet = textures.add(VFS::Path::NormalizedView("textures/sheet.dds"), large.get());

            // Held, as the identity a walk or the ring met it under holds it while it asks.
            const MaterialIndex material = scene.addMaterial(Material{ .mDiffuse = first });
            MaterialHold held = scene.holdMaterial(material, HoldTier::Shown);
            EXPECT_EQ(textures.getWant(first), std::nullopt) << "wanted at a level, though nothing asks it";

            // Step 34, footprint 2: level 12. Step 30, footprint -2, beside it: 8, the finer, stands.
            MaterialAsk far = scene.askMaterial(material, 34);
            EXPECT_TRUE(far.asksAt(34));
            EXPECT_FALSE(far.asksAt(30));
            EXPECT_EQ(textures.getWant(first), 12u);
            MaterialAsk near = scene.askMaterial(material, 30);
            EXPECT_EQ(textures.getWant(first), 8u);
            scene.unask(std::move(near));
            EXPECT_EQ(textures.getWant(first), 12u);
            // Given back once: the ask is empty, asks at no step, and a second giving back takes nothing more.
            // NOLINTBEGIN(bugprone-use-after-move): what the giving back left is what is under test.
            EXPECT_TRUE(near.empty());
            EXPECT_FALSE(near.asksAt(30));
            scene.unask(std::move(near));
            // NOLINTEND(bugprone-use-after-move)
            EXPECT_EQ(textures.getWant(first), 12u);

            // A placement the walk stands wearing it asks the finest, and taking it out gives the ring's back.
            const MeshIndex mesh = Testing::addQuadMesh(scene);
            const PlacementIndex placed = scene.addInstance(MeshInstance{ .mMesh = mesh, .mMaterial = material });
            EXPECT_EQ(textures.getWant(first), 0u);
            scene.dropInstance(placed, Stander::Walk);
            EXPECT_EQ(textures.getWant(first), 12u);

            // A transform that lays twice the texture each way stretches its area by 4: an offset of 11, level 13.
            Material stretched = scene.materials().getRows()[material];
            stretched.mUnitTransforms[0] = osg::Vec4f(2.0f, 2.0f, 0.0f, 0.0f);
            scene.setMaterial(material, stretched);
            EXPECT_EQ(textures.getWant(first), 13u);

            // Rewritten to name the other texture: the asks go with what it names.
            Material moved = stretched;
            moved.mDiffuse = second;
            scene.setMaterial(material, moved);
            EXPECT_EQ(textures.getWant(second), 13u);
            EXPECT_EQ(textures.getWant(first), std::nullopt) << "asked by nothing now";
            EXPECT_TRUE(textures.getRows()[first].mAsks.empty());

            // A sheet read by direction asks level 0 at any footprint.
            Material shining = moved;
            shining.mEnvironment = sheet;
            scene.setMaterial(material, shining);
            EXPECT_EQ(textures.getWant(sheet), 0u);
            EXPECT_FALSE(textures.getRows()[sheet].mAsks.empty()) << "asked, and at level 0";

            // A holder that reads a texture itself asks level 0, and gives it back with its hold.
            ReadingHold reading = scene.holdReading(second);
            EXPECT_EQ(textures.getWant(second), 0u);
            scene.drop(std::move(reading));
            EXPECT_EQ(textures.getWant(second), 13u);

            scene.unask(std::move(far));
            EXPECT_TRUE(scene.materials().getAsks(material).empty());
            EXPECT_TRUE(textures.getRows()[second].mAsks.empty());
            EXPECT_TRUE(textures.getRows()[sheet].mAsks.empty());
            scene.drop(std::move(held));
        }

        /// **A material's frames are held at its tier and asked as the map they turn is**, whichever of them its row
        /// names: a flipbook of a 1024-square frame (an offset of 10) and a 256-square one (0.5 log2(256 × 256) = 8)
        /// on unit 0, and a sheet read by direction. They follow the material's holds, its asks and its transform,
        /// stay as the row turns through them, go when others take their place, and go with the material.
        TEST(RtxTextureAsksTest, aMaterialsFramesAreHeldAtItsTierAndAskedAsTheMapTheyTurnIs)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            TextureTable& textures = scene.textures();

            const osg::ref_ptr<osg::Image> large = Testing::makeImage("textures/large.dds", 1024, 1024);
            const osg::ref_ptr<osg::Image> small = Testing::makeImage("textures/small.dds", 256, 256);
            const TextureIndex shown = textures.add(VFS::Path::NormalizedView("textures/shown.dds"), large.get());
            const TextureIndex next = textures.add(VFS::Path::NormalizedView("textures/next.dds"), large.get());
            const TextureIndex last = textures.add(VFS::Path::NormalizedView("textures/last.dds"), small.get());
            const TextureIndex sheet = textures.add(VFS::Path::NormalizedView("textures/sheet.dds"), large.get());

            const MaterialIndex material = scene.addMaterial(Material{ .mDiffuse = shown });
            EXPECT_TRUE(scene.materials().getFrames(material).empty());
            MaterialHold held = scene.holdMaterial(material, HoldTier::Shown);

            // Step 34, footprint 2: level 12 of the large frames and 10 of the small, and 0 of the sheet.
            MaterialAsk far = scene.askMaterial(material, 34);
            const std::array<MaterialFrame, 4> frames{ MaterialFrame{ .mTexture = shown, .mUnit = std::uint8_t{ 0 } },
                MaterialFrame{ .mTexture = next, .mUnit = std::uint8_t{ 0 } },
                MaterialFrame{ .mTexture = last, .mUnit = std::uint8_t{ 0 } },
                MaterialFrame{ .mTexture = sheet, .mUnit = std::nullopt } };
            scene.setFrames(material, frames);
            EXPECT_TRUE(std::ranges::equal(scene.materials().getFrames(material), frames));
            EXPECT_EQ(textures.getTier(next), HoldTier::Shown);
            EXPECT_EQ(textures.getTier(sheet), HoldTier::Shown);
            EXPECT_EQ(textures.getWant(shown), 12u);
            EXPECT_EQ(textures.getWant(next), 12u);
            EXPECT_EQ(textures.getWant(last), 10u);
            EXPECT_EQ(textures.getWant(sheet), 0u);
            EXPECT_FALSE(textures.getRows()[sheet].mAsks.empty()) << "asked, and at level 0";

            // A finer ask of the material is one of every frame, and its going is theirs: step 30, levels 8 and 6.
            MaterialAsk near = scene.askMaterial(material, 30);
            EXPECT_EQ(textures.getWant(next), 8u);
            EXPECT_EQ(textures.getWant(last), 6u);
            scene.unask(std::move(near));
            EXPECT_EQ(textures.getWant(next), 12u);
            EXPECT_EQ(textures.getWant(last), 10u);

            // A better hold on the material is one on every frame, and gives them back to the tier under it.
            MaterialHold nearer = scene.holdMaterial(material, HoldTier::Near);
            EXPECT_EQ(textures.getTier(next), HoldTier::Near);
            EXPECT_EQ(textures.getTier(sheet), HoldTier::Near);
            scene.drop(std::move(nearer));
            EXPECT_EQ(textures.getTier(next), HoldTier::Shown);

            // A transform that stretches the unit's area by 4 moves each frame read through it one level, and the
            // sheet none.
            Material stretched = scene.materials().getRows()[material];
            stretched.mUnitTransforms[0] = osg::Vec4f(2.0f, 2.0f, 0.0f, 0.0f);
            scene.setMaterial(material, stretched);
            EXPECT_EQ(textures.getWant(next), 13u);
            EXPECT_EQ(textures.getWant(last), 11u);
            EXPECT_EQ(textures.getWant(sheet), 0u);

            // A transform that scrolls stretches nothing: no frame's level moves.
            Material scrolled = stretched;
            scrolled.mUnitTransforms[0] = osg::Vec4f(2.0f, 2.0f, 0.25f, 0.5f);
            scene.setMaterial(material, scrolled);
            EXPECT_EQ(textures.getWant(next), 13u);
            EXPECT_EQ(textures.getWant(last), 11u);

            // The flipbook turns: the row names the next frame, and every frame stays as it was held and asked.
            Material turned = scrolled;
            turned.mDiffuse = next;
            scene.setMaterial(material, turned);
            EXPECT_TRUE(std::ranges::equal(scene.materials().getFrames(material), frames));
            EXPECT_EQ(textures.getWant(shown), 13u) << "held ahead of its next turn";
            EXPECT_EQ(textures.getTier(shown), HoldTier::Shown);
            EXPECT_EQ(textures.getWant(next), 13u);
            EXPECT_EQ(textures.getWant(last), 11u);

            // Other frames in their place: what the material stops holding goes, here to nothing, and what it holds
            // still stands as it did.
            const std::array<MaterialFrame, 1> fewer{ MaterialFrame{ .mTexture = next, .mUnit = std::uint8_t{ 0 } } };
            scene.setFrames(material, fewer);
            EXPECT_TRUE(std::ranges::equal(scene.materials().getFrames(material), fewer));
            EXPECT_FALSE(textures.isLive(shown));
            EXPECT_FALSE(textures.isLive(last));
            EXPECT_FALSE(textures.isLive(sheet));
            EXPECT_EQ(textures.getWant(next), 13u);
            EXPECT_EQ(textures.getTier(next), HoldTier::Shown);

            // No frames: the row's own map alone holds and asks what it names.
            scene.setFrames(material, {});
            EXPECT_TRUE(scene.materials().getFrames(material).empty());
            EXPECT_EQ(textures.getWant(next), 13u);

            // And the frames go with the material, whose slot the next material finds holding none.
            scene.setFrames(material, fewer);
            scene.unask(std::move(far));
            EXPECT_TRUE(textures.getRows()[next].mAsks.empty());
            scene.drop(std::move(held));
            EXPECT_FALSE(textures.isLive(next));
            const MaterialIndex after = scene.addMaterial(Material{});
            EXPECT_EQ(after, material);
            EXPECT_TRUE(scene.materials().getFrames(after).empty());
        }
    }
}
