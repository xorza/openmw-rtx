#include <array>
#include <cstdint>
#include <span>

#include <gtest/gtest.h>

#include <osg/Matrixf>
#include <osg/Vec2i>
#include <osg/Vec3f>

#include <apps/components_tests/rtx/support/death.hpp>
#include <components/esm3/refnum.hpp>
#include <components/rtx/mirror/cells/heldcell.hpp>
#include <components/rtx/mirror/cells/referenceword.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>
#include <components/terrain/pagedcellref.hpp>

namespace Rtx
{
    namespace
    {
        constexpr ESM::RefNum sLantern{ 7, 1 };
        constexpr ESM::RefNum sCrate{ 3, 1 };
        constexpr ESM::RefNum sDoor{ 9, 0 };

        /// **The one rule of what the game's word keeps down**, for every gate state and every word: a reference
        /// deleted or moved away stands under nothing; one behind no gate, or behind a gate that has not decided,
        /// stands by its script's word; a gate that decided answers over the script, open or closed; and a gate
        /// never told keeps its references down.
        TEST(RtxReferenceWordTest, aGateThatDecidedAnswersOverAScriptAndNothingOverADeletion)
        {
            struct Case
            {
                Terrain::GateState mGate;
                bool mDisabled;
                bool mStands;
            };
            constexpr std::array<Case, 8> cases{ {
                { Terrain::GateState::Open, false, true },
                { Terrain::GateState::Open, true, true },
                { Terrain::GateState::Closed, false, false },
                { Terrain::GateState::Closed, true, false },
                { Terrain::GateState::Unknown, false, false },
                { Terrain::GateState::Unknown, true, false },
                { Terrain::GateState::Undecided, false, true },
                { Terrain::GateState::Undecided, true, false },
            } };

            ReferenceWord word;
            EXPECT_EQ(word.stateOf(4), Terrain::GateState::Unknown) << "a gate never told";
            for (const Case& one : cases)
            {
                SCOPED_TRACE(static_cast<std::int32_t>(one.mGate));
                SCOPED_TRACE(one.mDisabled);
                word.setGate(4, one.mGate);
                EXPECT_EQ(word.stateOf(4), one.mGate);
                EXPECT_EQ(word.stateOf(5), Terrain::GateState::Unknown) << "the gate past the last one told";

                ReferenceState gated{ .mRefNum = sCrate, .mGate = 4, .mDisabled = one.mDisabled };
                EXPECT_EQ(word.standsBy(gated), one.mStands);
                gated.mBlacklisted = true;
                EXPECT_FALSE(word.standsBy(gated));
                gated.mBlacklisted = false;
                gated.mAway = true;
                EXPECT_FALSE(word.standsBy(gated));

                const ReferenceState ungated{ .mRefNum = sCrate, .mDisabled = one.mDisabled };
                EXPECT_EQ(word.standsBy(ungated), !one.mDisabled) << "no gate, so the script's word";
            }
            Testing::expectAssertDies(
                [&] { word.setGate(Terrain::sNoGate, Terrain::GateState::Open); }, "a gate told of that is none");
        }

        /// **The word is kept for the cells not yet held**: a reference a script disabled is heard disabled until it
        /// is enabled again, a deleted one is heard deleted whatever a script says after, and each with the gate
        /// its cell names. A placement shown in no mode of the day stands under no word.
        TEST(RtxReferenceWordTest, whatWasSaidIsHeardByACellHeldLater)
        {
            ReferenceWord word;
            EXPECT_EQ(word.heard(sCrate, 2).mRefNum, sCrate);
            EXPECT_EQ(word.heard(sCrate, 2).mGate, 2u);
            EXPECT_FALSE(word.heard(sCrate, 2).mDisabled);
            EXPECT_FALSE(word.heard(sCrate, 2).mBlacklisted);

            word.setEnabled(sLantern, false);
            word.setEnabled(sCrate, false);
            word.setEnabled(sCrate, false);
            EXPECT_TRUE(word.heard(sCrate, Terrain::sNoGate).mDisabled);
            EXPECT_TRUE(word.heard(sLantern, Terrain::sNoGate).mDisabled);
            EXPECT_FALSE(word.heard(sDoor, Terrain::sNoGate).mDisabled);
            word.setEnabled(sCrate, true);
            EXPECT_FALSE(word.heard(sCrate, Terrain::sNoGate).mDisabled) << "disabled twice and enabled once";
            EXPECT_TRUE(word.heard(sLantern, Terrain::sNoGate).mDisabled);

            EXPECT_TRUE(word.blacklist(sDoor));
            EXPECT_FALSE(word.blacklist(sDoor)) << "told twice";
            word.setEnabled(sDoor, true);
            EXPECT_TRUE(word.heard(sDoor, Terrain::sNoGate).mBlacklisted);
            EXPECT_FALSE(word.standsBy(word.heard(sDoor, Terrain::sNoGate)));

            // The day-night mode: a placement of the night's child stands at night and not by day.
            const NightDayModes lit = NightDayModes::only(NightDayMode::ExteriorNight);
            ReferenceState crate = word.heard(sCrate, Terrain::sNoGate);
            EXPECT_FALSE(word.stands(lit, crate)) << "the default mode shows the night's child";
            EXPECT_TRUE(word.setNightDay(NightDayMode::ExteriorNight));
            EXPECT_FALSE(word.setNightDay(NightDayMode::ExteriorNight)) << "the mode told twice changed twice";
            EXPECT_TRUE(word.stands(lit, crate));
            crate.mDisabled = true;
            EXPECT_FALSE(word.stands(lit, crate));

            word.forget();
            EXPECT_FALSE(word.heard(sLantern, Terrain::sNoGate).mDisabled);
            EXPECT_FALSE(word.heard(sDoor, Terrain::sNoGate).mBlacklisted);
        }

        /// **Where the game holds a reference is one entry a reference, sorted by the reference**, told known from
        /// its second move, and keeping the home its cell was found at between moves; forgotten with the game.
        TEST(RtxReferenceWordTest, aMoveIsOneEntryAReferenceAndKnownFromItsSecond)
        {
            ReferenceWord word;
            const osg::Matrixf swung = osg::Matrixf::translate(osg::Vec3f(1.0f, 2.0f, 3.0f));
            const osg::Matrixf back = osg::Matrixf::translate(osg::Vec3f(4.0f, 5.0f, 6.0f));

            const ReferenceWord::MovedEntry first = word.move(sLantern, swung, false);
            EXPECT_FALSE(first.mKnown);
            EXPECT_EQ(first.mMoved.mRefNum, sLantern);
            EXPECT_EQ(first.mMoved.mTransform, swung);
            EXPECT_FALSE(first.mMoved.mAway);
            EXPECT_FALSE(first.mMoved.mHome.has_value());
            first.mMoved.mHome = osg::Vec2i(3, 0);

            EXPECT_FALSE(word.move(sCrate, swung, true).mKnown);
            const ReferenceWord::MovedEntry again = word.move(sLantern, back, true);
            EXPECT_TRUE(again.mKnown);
            EXPECT_EQ(again.mMoved.mTransform, back);
            EXPECT_TRUE(again.mMoved.mAway);
            EXPECT_EQ(again.mMoved.mHome, osg::Vec2i(3, 0)) << "the home found at the first move";

            const std::span<ReferenceWord::Moved> moved = word.getMoved();
            ASSERT_EQ(moved.size(), 2u);
            EXPECT_EQ(moved[0].mRefNum, sCrate);
            EXPECT_EQ(moved[1].mRefNum, sLantern);

            word.forget();
            EXPECT_TRUE(word.getMoved().empty());
            EXPECT_FALSE(word.move(sLantern, swung, false).mKnown);
        }
    }
}
