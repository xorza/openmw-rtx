#include <gtest/gtest.h>

#include <components/misc/worldposition.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtxvulkan/scene/toplevelplan.hpp>

namespace Rtx
{
    namespace
    {
        using Mode = TopLevelPlan::Mode;

        const SceneOrigin sHere;
        const SceneOrigin sFar = SceneOrigin::nearest(Misc::WorldPosition(1.0e6, 0.0, 0.0));

        /// **A top level never recorded is built, and one recorded stands until a row is written, a structure is
        /// refit or the frame's origin moves.** Recorded over 5 writes about the origin, 2 shapes and 10 placed: it
        /// stands at 5 writes there with nothing refit, and at none of 6 writes, another origin or a refit.
        TEST(RtxTopLevelPlanTest, aTopLevelStandsUntilARowIsWrittenAStructureRefitOrTheOriginMoves)
        {
            ASSERT_NE(sHere, sFar);
            TopLevelPlan plan;
            EXPECT_FALSE(plan.stands(0, sHere, false)) << "an empty world's top level, never recorded";
            EXPECT_EQ(plan.modeFor(0, 0), Mode::Build);

            plan.recorded({ .mWrites = 5, .mAbout = sHere, .mShapes = 2, .mPlaced = 10 });
            EXPECT_TRUE(plan.stands(5, sHere, false));
            EXPECT_FALSE(plan.stands(6, sHere, false)) << "a row written";
            EXPECT_FALSE(plan.stands(5, sFar, false)) << "a frame about another origin";
            EXPECT_FALSE(plan.stands(5, sHere, true)) << "a refit, whose bounds the top level caches";
        }

        /// **Recorded again, it is updated where only its instances' places moved and built where its shape did.**
        /// The same 2 shapes and 10 placed are an update however many rows were written; a third shape or an
        /// eleventh placed is a build.
        TEST(RtxTopLevelPlanTest, aTopLevelIsUpdatedWhereOnlyPlacesMovedAndBuiltWhereItsShapeDid)
        {
            TopLevelPlan plan;
            plan.recorded({ .mWrites = 5, .mAbout = sHere, .mShapes = 2, .mPlaced = 10 });
            EXPECT_EQ(plan.modeFor(2, 10), Mode::Update);
            EXPECT_EQ(plan.modeFor(3, 10), Mode::Build) << "a row's shape changed";
            EXPECT_EQ(plan.modeFor(2, 11), Mode::Build) << "another row places an instance";
            EXPECT_EQ(plan.modeFor(2, 9), Mode::Build) << "a row places none any more";

            plan.recorded({ .mWrites = 9, .mAbout = sFar, .mShapes = 3, .mPlaced = 11 });
            EXPECT_EQ(plan.modeFor(3, 11), Mode::Update);
            EXPECT_TRUE(plan.stands(9, sFar, false));
            EXPECT_FALSE(plan.stands(5, sHere, false)) << "what it was recorded over before";
        }

        /// **A structure built is a top level to record, whatever its rows say, and a top level made anew is
        /// built.** A bottom level built leaves the rows as they were and the top level no longer standing, yet
        /// still an update, its shape being the same; the top level's own structure made anew is a build, which an
        /// update cannot start from, and stands or not as the rows say.
        TEST(RtxTopLevelPlanTest, aStructureBuiltRecordsAndATopLevelMadeAnewBuilds)
        {
            TopLevelPlan plan;
            plan.recorded({ .mWrites = 5, .mAbout = sHere, .mShapes = 2, .mPlaced = 10 });

            plan.structureBuilt();
            EXPECT_FALSE(plan.stands(5, sHere, false));
            EXPECT_EQ(plan.modeFor(2, 10), Mode::Update);
            plan.recorded({ .mWrites = 5, .mAbout = sHere, .mShapes = 2, .mPlaced = 10 });
            EXPECT_TRUE(plan.stands(5, sHere, false));

            plan.madeAnew();
            EXPECT_EQ(plan.modeFor(2, 10), Mode::Build);
            EXPECT_TRUE(plan.stands(5, sHere, false)) << "the rows it was recorded over are as they were";
            plan.recorded({ .mWrites = 5, .mAbout = sHere, .mShapes = 2, .mPlaced = 10 });
            EXPECT_EQ(plan.modeFor(2, 10), Mode::Update);
        }
    }
}
