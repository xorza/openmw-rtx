#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Drawable>
#include <osg/Geometry>
#include <osg/Matrixf>
#include <osg/StateSet>
#include <osg/Vec2i>
#include <osg/Vec3f>
#include <osg/Vec4i>

#include <apps/components_tests/rtx/support/geometry.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/refnum.hpp>
#include <components/misc/constants.hpp>
#include <components/rtx/mirror/cells/cellholds.hpp>
#include <components/rtx/mirror/cells/cellplacer.hpp>
#include <components/rtx/mirror/cells/heldcell.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/worldaround.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/reading/materialreading.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/mirror/walk/materialresolver.hpp>
#include <components/rtx/mirror/walk/sceneadopter.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/sceneutil/lightcommon.hpp>
#include <components/terrain/pagedcellref.hpp>

namespace Rtx
{
    namespace
    {
        constexpr float sCellSize = static_cast<float>(Constants::CellSizeInUnits);
        /// The lantern and the brazier of the cell three east, which the tests speak of: a reference is one cell's,
        /// numbered by its cell's column here.
        constexpr ESM::RefNum sLantern{ 37, 1 };
        constexpr ESM::RefNum sBrazier{ 38, 1 };

        /// A cell of two lamps and nothing else, as a reader hands one over: the lantern behind no gate, the
        /// brazier behind gate 2, each a hundred units above its cell's corner.
        PreparedCell lampsAt(const osg::Vec2i& cell)
        {
            const auto column = static_cast<std::uint32_t>(cell.x());
            ESM::Light record;
            record.mData.mRadius = 100;
            record.mData.mColor = 0x00FFFFFF;
            record.mData.mFlags = 0;

            const osg::Vec3f corner(
                static_cast<float>(cell.x()) * sCellSize, static_cast<float>(cell.y()) * sCellSize, 100.0f);
            PreparedCell prepared;
            prepared.mCell = cell;
            prepared.mLights.push_back(PreparedLight{ .mAnchor = osg::Vec3f(),
                .mTransform = osg::Matrixf::translate(corner + osg::Vec3f(10.0f, 0.0f, 0.0f)),
                .mRefNum = ESM::RefNum{ 10 * column + 7, 1 },
                .mRecord = SceneUtil::LightCommon(record) });
            prepared.mLights.push_back(PreparedLight{ .mAnchor = osg::Vec3f(),
                .mTransform = osg::Matrixf::translate(corner + osg::Vec3f(20.0f, 0.0f, 0.0f)),
                .mRefNum = ESM::RefNum{ 10 * column + 8, 1 },
                .mGate = 2,
                .mRecord = SceneUtil::LightCommon(record) });
            return prepared;
        }

        /// A world four cells of reach about the origin's cell, the game's own grid the three by three about it.
        WorldAround aroundOrigin()
        {
            WorldAround around;
            around.mWorld.mGrid = CellGrid(sCellSize);
            around.mEye = osg::Vec3f(0.5f * sCellSize, 0.5f * sCellSize, 0.0f);
            around.mReach = 4.0f * sCellSize;
            around.mActiveGrid = osg::Vec4i(-1, -1, 2, 2);
            return around;
        }

        /// **The cell ring's holds count the cells naming a model, with no scene and no reader**: a model is known
        /// from the first cell that names it to the last that lets go, and known again as another.
        TEST(RtxCellHoldsTest, aModelIsKnownWhileACellNamesIt)
        {
            CellHolds holds;
            PreparedModel fern;
            PreparedModel rock;

            CellHolds::HeldModel& known = holds.know(fern);
            EXPECT_EQ(known.mModel, &fern);
            EXPECT_EQ(known.mNamed, 0u) << "counted by the cell that names it, not by the asking";
            ++known.mNamed;
            ++holds.know(fern).mNamed;
            ++holds.know(rock).mNamed;
            EXPECT_EQ(holds.knownOf(fern).mNamed, 2u);
            EXPECT_EQ(&holds.knownOf(fern), &holds.know(fern)) << "one entry a model";

            holds.release(fern);
            EXPECT_EQ(holds.knownOf(fern).mNamed, 1u);
            holds.release(fern);
            EXPECT_EQ(holds.know(fern).mNamed, 0u) << "known again as a model no cell names";
            EXPECT_EQ(holds.knownOf(rock).mNamed, 1u);

            holds.forget();
            EXPECT_EQ(holds.know(rock).mNamed, 0u);
            EXPECT_EQ(holds.getPastRoom(), 0u);
        }

        /// **A placer alone stands a held cell's lamps by the reach, the game's own grid and the game's word**, with
        /// no reader's thread and no walk: a cell in the reach and outside the grid lights its lamps on every
        /// place, one behind a gate only once the gate opens; a cell of the grid lights none, the game's graph
        /// carrying its own; a script's word, a move away and a deletion each take a lamp down, and a new game
        /// brings back all but what the gates keep.
        TEST(RtxCellPlacerTest, aHeldCellsLampsStandByTheReachTheGridAndTheGamesWord)
        {
            SceneIdentities identities;
            SceneDesc scene{ identities };
            CellPlacer placer(scene);
            CellHolds holds;
            ExtractionStats stats;
            const WorldAround around = aroundOrigin();
            const auto lit = [&] {
                scene.clearPlacement();
                const std::uint32_t stood = placer.place(around, {}, std::nullopt);
                EXPECT_EQ(scene.lights().size(), stood);
                return stood;
            };

            const PreparedCell far = lampsAt(osg::Vec2i(3, 0));
            const PreparedCell home = lampsAt(osg::Vec2i(0, 0));
            const PreparedCell past = lampsAt(osg::Vec2i(9, 0));
            placer.holdCell(far, around, stats, holds);
            placer.holdCell(home, around, stats, holds);
            placer.holdCell(past, around, stats, holds);
            EXPECT_EQ(placer.getHeldCount(), 3u);
            EXPECT_TRUE(placer.holds(osg::Vec2i(3, 0)));
            EXPECT_FALSE(placer.holds(osg::Vec2i(4, 0)));
            EXPECT_EQ(stats.mMeshesAdded, 0u) << "a cell of no land stood a ground";
            EXPECT_FALSE(placer.standsGround(osg::Vec2i(3, 0)));

            // The far cell's lantern alone: its brazier's gate was never told, the home cell is the game's and the
            // third is past the reach.
            EXPECT_EQ(lit(), 1u);
            ASSERT_EQ(scene.lights().size(), 1u);
            EXPECT_EQ(scene.lights()[0].mPosition, osg::Vec3f(3.0f * sCellSize + 10.0f, 0.0f, 100.0f));

            placer.setGate(2, Terrain::GateState::Open);
            EXPECT_EQ(lit(), 2u);
            std::vector<GateVerdict> verdicts;
            placer.collectGateVerdicts(osg::Vec4i(3, 0, 4, 1), verdicts);
            ASSERT_EQ(verdicts.size(), 1u);
            EXPECT_EQ(verdicts[0].mRefNum, sBrazier);
            EXPECT_TRUE(verdicts[0].mStands);
            placer.setGate(2, Terrain::GateState::Closed);
            EXPECT_EQ(lit(), 1u);
            placer.setGate(2, Terrain::GateState::Open);

            // A script's word, in the cells held at once.
            placer.setReferenceEnabled(sLantern, false);
            EXPECT_EQ(lit(), 1u);
            placer.setReferenceEnabled(sLantern, true);
            EXPECT_EQ(lit(), 2u);

            // Moved within its cell it lights where the game holds it; moved away it lights nowhere.
            const ReferencePlace swung{
                .mPosition = osg::Vec3f(3.5f * sCellSize, 64.0f, 300.0f), .mRotation = osg::Vec3f(), .mScale = 1.0f
            };
            placer.moveReference(sLantern, swung, ReferenceStands::InItsCell);
            EXPECT_EQ(lit(), 2u);
            bool found = false;
            for (const Light& light : scene.lights())
                found = found || light.mPosition == osg::Vec3f(3.5f * sCellSize, 64.0f, 300.0f);
            EXPECT_TRUE(found) << "the lantern lit where the content placed it";
            placer.moveReference(sLantern, swung, ReferenceStands::Away);
            EXPECT_EQ(lit(), 1u);

            placer.blacklistReference(sBrazier);
            EXPECT_EQ(lit(), 0u);
            placer.setReferenceEnabled(sBrazier, true);
            EXPECT_EQ(lit(), 0u) << "a deleted reference a script enabled stood again";

            // A new game: the content's place and the content's word, and the gate as the game last told it.
            placer.forgetReferences();
            EXPECT_EQ(lit(), 2u);
            EXPECT_EQ(scene.lights()[0].mPosition, osg::Vec3f(3.0f * sCellSize + 10.0f, 0.0f, 100.0f));

            EXPECT_EQ(
                placer.dropUnless([](const HeldCell& cell) { return cell.mCell.x() == 0; }, [](const HeldCell&) {}),
                2u);
            EXPECT_EQ(placer.getHeldCount(), 1u);
            EXPECT_EQ(lit(), 0u) << "the game's own cell lit a lamp of the ring's";
            EXPECT_EQ(placer.dropUnless([](const HeldCell&) { return false; }, [](const HeldCell&) {}), 1u);
            EXPECT_TRUE(scene.isEmpty());
        }

        /// What a ring adopts through where no walk stands behind it: one drawable answered with no row, as the
        /// walk answers one it refused, and every other with `mMesh`.
        class OneRefused final : public SceneAdopter
        {
        public:
            OneRefused(SceneDesc& scene, const osg::Drawable& refused, const MeshIndex mesh)
                : mScene(scene)
                , mRefused(refused)
                , mMesh(mesh)
            {
            }

            MaterialResolver::Resolved adoptMaterial(
                const MaterialReading&, std::span<const osg::StateSet* const>, std::span<const FlippedMap>) override
            {
                return {};
            }

            MeshIndex adoptMesh(const osg::Drawable& drawable, const PackedMesh&) override
            {
                return &drawable == &mRefused ? MeshIndex(sNoRow) : mMesh;
            }

            void releaseMesh(const osg::Drawable&) override {}
            void releaseMaterial(const osg::StateSet*) override {}
            SceneDesc& getScene() override { return mScene; }
            ExtractionStats& getStats() override { return mStats; }

        private:
            SceneDesc& mScene;
            const osg::Drawable& mRefused;
            MeshIndex mMesh;
            ExtractionStats mStats;
        };

        /// **A part whose mesh the walk refused is no placement, and its model's other parts stand**: a reference
        /// of a model of two parts, the first adopted with no row. The cell holds one placement, which stands in
        /// the reach, and a placement of no row indexed the mesh table at its end.
        /// **A cell says between which two radii its size rule's answer stands** (`HeldCell::show`): three references
        /// of radii 5, 4 and 3, the first of two placements, so four placements of radii squared 25, 25, 16 and 9.
        /// None shown stands under any threshold down to the largest radius, 25; the first shown alone has its
        /// second placement, of the same radius, for the first hidden; three shown stand between 9 and 16; and all
        /// four stand above any threshold up to the smallest, 9.
        TEST(RtxCellPlacerTest, aCellSaysBetweenWhichTwoRadiiItsSizeRulesAnswerStands)
        {
            constexpr float sInfinity = std::numeric_limits<float>::infinity();
            HeldCell cell;
            constexpr std::array<float, 3> sRadii{ 5.0f, 4.0f, 3.0f };
            constexpr std::array<std::uint32_t, 4> sReferences{ 0, 0, 1, 2 };
            for (const float radius : sRadii)
                cell.mReferences.emplace_back().mRadius = radius;
            for (const std::uint32_t reference : sReferences)
                cell.mPlacements.emplace_back().mReference = reference;
            EXPECT_EQ(cell.mShownAt, sInfinity) << "a cell that holds nothing searches for nothing";
            EXPECT_EQ(cell.mHiddenAt, -sInfinity);

            struct Case
            {
                std::size_t mShown;
                float mShownAt;
                float mHiddenAt;
            };
            constexpr std::array sCases{
                Case{ .mShown = 0, .mShownAt = sInfinity, .mHiddenAt = 25.0f },
                Case{ .mShown = 1, .mShownAt = 25.0f, .mHiddenAt = 25.0f },
                Case{ .mShown = 3, .mShownAt = 16.0f, .mHiddenAt = 9.0f },
                Case{ .mShown = 4, .mShownAt = 9.0f, .mHiddenAt = -sInfinity },
            };
            for (const Case& expected : sCases)
            {
                SCOPED_TRACE(expected.mShown);
                cell.show(expected.mShown);
                EXPECT_EQ(cell.mShown, expected.mShown);
                EXPECT_EQ(cell.mShownAt, expected.mShownAt);
                EXPECT_EQ(cell.mHiddenAt, expected.mHiddenAt);
            }
        }

        TEST(RtxCellPlacerTest, aPartWithNoMeshRowIsNoPlacement)
        {
            SceneIdentities identities;
            SceneDesc scene{ identities };
            const MeshIndex mesh = Testing::addQuadMesh(scene);

            PreparedModel model;
            model.mRadius = 500.0f;
            for (std::uint32_t part = 0; part < 2; ++part)
            {
                PreparedPart& made = model.mParts.emplace_back();
                made.mDrawable = new osg::Geometry;
            }

            PreparedCell cell;
            cell.mCell = osg::Vec2i(3, 0);
            cell.mModels.push_back(&model);
            cell.mRefs.push_back(PreparedRef{ .mModel = 0,
                .mRefNum = ESM::RefNum{ 41, 1 },
                .mTransform = osg::Matrixf::translate(3.5f * sCellSize, 0.5f * sCellSize, 0.0f),
                .mRadius = 500.0f });

            CellHolds holds;
            OneRefused adopter(scene, *model.mParts[0].mDrawable, mesh);
            ++holds.know(model).mNamed;
            holds.adoptParts(holds.knownOf(model), adopter);
            ASSERT_EQ(holds.knownOf(model).mParts.size(), 2u);
            ASSERT_EQ(holds.knownOf(model).mParts[0].mMesh, sNoRow);

            CellPlacer placer(scene);
            ExtractionStats stats;
            const WorldAround around = aroundOrigin();
            placer.holdCell(cell, around, stats, holds);
            scene.clearPlacement();
            placer.place(around, {}, std::nullopt);
            EXPECT_EQ(scene.placements().getCounts().mPlaced, 1u);

            placer.dropUnless([](const HeldCell&) { return false; }, [](const HeldCell&) {});
            EXPECT_EQ(scene.placements().getCounts().mPlaced, 0u);
        }
    }
}
