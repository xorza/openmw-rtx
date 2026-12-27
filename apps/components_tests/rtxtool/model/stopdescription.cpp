#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Vec2d>
#include <sol/sol.hpp> // IWYU pragma: keep: sol's umbrella, which its parts are not to be included apart from

#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/hourdescription.hpp>
#include <apps/rtxtool/model/stopdescription.hpp>
#include <apps/rtxtool/model/viewfile.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtx/world/weather.hpp>
#include <components/testing/util.hpp>

namespace RtxTool
{
    namespace
    {
        RtxTool::Place makeSpot()
        {
            return RtxTool::Place{
                .mName = "balmora-mages-guild",
                .mNote = "a guild interior, dense with clutter",
                .mStand = { .mCell = CellAddress("Balmora, Guild of Mages"),
                    .mEye = Misc::WorldPosition(-283.29843, -671.29584, -580.77014),
                    .mLook = Misc::WorldPosition(503.60007, -1265.436, -747.46844) },
                .mSky = { .mHour = 12.0f, .mDay = 0, .mWeather = Rtx::Weather::Clear },
            };
        }

        TEST(RtxViewpointTest, aSpotSaysWhichWayItFaces)
        {
            const auto facing = [](float x, float y, float z) {
                return RtxTool::Stand{ .mEye = Misc::WorldPosition(), .mLook = Misc::WorldPosition(x, y, z) };
            };

            // Due north, and the one case the swapped `atan2` also gets right.
            EXPECT_NEAR(bearingOf(facing(0.0f, 100.0f, 0.0f)), 0.0f, 1e-3f);
            EXPECT_NEAR(bearingOf(facing(100.0f, 100.0f, 0.0f)), 45.0f, 1e-3f) << "north-east";
            EXPECT_NEAR(bearingOf(facing(100.0f, 0.0f, 0.0f)), 90.0f, 1e-3f) << "due east";
            // Wrapped rather than negative: a compass has no -90.
            EXPECT_NEAR(bearingOf(facing(-100.0f, 0.0f, 0.0f)), 270.0f, 1e-3f) << "due west";

            // Equal parts along and up is forty-five degrees, and the sign is up rather than down.
            EXPECT_NEAR(climbOf(facing(0.0f, 100.0f, 100.0f)), 45.0f, 1e-3f);
            EXPECT_NEAR(climbOf(facing(0.0f, 100.0f, 0.0f)), 0.0f, 1e-3f);
            EXPECT_NEAR(climbOf(facing(0.0f, 100.0f, -100.0f)), -45.0f, 1e-3f);
            // Straight down, where the horizontal part is zero and `asin` is handed exactly -1.
            EXPECT_NEAR(climbOf(facing(0.0f, 0.0f, -100.0f)), -90.0f, 1e-3f);
        }

        /// The readable line, which is the one nobody parses and everybody reads.
        TEST(RtxViewpointTest, theSpotLineSaysWhereAndWhen)
        {
            const std::string line = describeSpot(makeSpot());
            EXPECT_EQ(line,
                "# Balmora, Guild of Mages at -283, -671, -581 \u2014 bearing 127\u00b0, climb -10\u00b0 \u2014 day 0, "
                "12:00, "
                "Clear\n");

            // A quarter past five in the evening, because a decimal hour is not a time anyone reads.
            RtxTool::Place evening = makeSpot();
            evening.mSky.mHour = 17.25f;
            evening.mSky.mWeather = Rtx::Weather::Ashstorm;
            EXPECT_NE(describeSpot(evening).find("17:15, Ashstorm"), std::string::npos) << describeSpot(evening);
        }

        /// The command names every condition, the defaults included, and the numbers the block
        /// writes: what it starts is the frame that was looked at, and not one an option was left
        /// to decide.
        TEST(RtxViewpointTest, theCommandLineNamesEveryCondition)
        {
            EXPECT_EQ(describeCommand(makeSpot()),
                "# openmw-rtxtool view --cell=\"Balmora, Guild of Mages\" --pos=-283.29843,-671.29584,-580.77014 "
                "--look=503.60007,-1265.436,-747.46844 --hour=12 --day=0 --weather=Clear\n");

            RtxTool::Place dawn = makeSpot();
            dawn.mSky.mHour = 6.5f;
            dawn.mSky.mDay = 17;
            dawn.mSky.mWeather = Rtx::Weather::Thunderstorm;
            EXPECT_NE(describeCommand(dawn).find("--hour=6.5 --day=17 --weather=Thunderstorm"), std::string::npos)
                << describeCommand(dawn);

            // **What the line has no option for is said after it**, as the comment a shell takes it for.
            RtxTool::Place lampless = makeSpot();
            lampless.mStand.mLamps = false;
            lampless.mStand.mArms = "iron longsword";
            EXPECT_TRUE(
                describeCommand(lampless).ends_with("--weather=Clear # the block alone says lamps = false # the "
                                                    "block alone says arms = iron longsword\n"))
                << describeCommand(lampless);

            // **A note begins as its place, but for what a frame says of it**: the eye, the look and the sky.
            const RtxTool::Place noted = unstood(lampless);
            EXPECT_EQ(noted.mName, "balmora-mages-guild");
            EXPECT_EQ(noted.mNote, "a guild interior, dense with clutter");
            EXPECT_EQ(noted.mStand.mCell, CellAddress("Balmora, Guild of Mages"));
            EXPECT_FALSE(noted.mStand.mLamps);
            EXPECT_EQ(noted.mStand.mArms, "iron longsword");
            EXPECT_EQ(noted.mStand.mEye, std::nullopt);
            EXPECT_EQ(noted.mStand.mLook, std::nullopt);
            EXPECT_EQ(noted.mSky.mHour, std::nullopt);
            EXPECT_EQ(noted.mSky.mDay, std::nullopt);
            EXPECT_EQ(noted.mSky.mWeather, std::nullopt);

            // An air is named last, where it is known, as the one argument `--air` reads back.
            dawn.mSky.mAir = Rtx::AirClock{ .mSky = { .mSeconds = 0.1, .mCloudScroll = 0.25f },
                .mCarried = osg::Vec2d(-2041.5, 5432.25) };
            EXPECT_TRUE(describeCommand(dawn).ends_with("--weather=Thunderstorm --air=0.1,0.25,-2041.5,5432.25\n"))
                << describeCommand(dawn);
        }

        /// **The symmetry, asserted rather than assumed**: what the window prints, the view file reads,
        /// and what comes back is the camera that was standing there. **Everything P writes, and not only
        /// the block half of it**: the readable line goes in front and would be pasted with it, so the
        /// view file must take it as a comment. Exact equality on the numbers and not a tolerance: the
        /// block is written shortest round-trip so that a saved viewpoint is the viewpoint.
        TEST(RtxViewpointTest, theBlockItPrintsIsTheBlockTheViewFileReads)
        {
            const RtxTool::Place spot = makeSpot();

            // The whole of what a window prints, because the command line is pasted with the rest
            // and has to read as a comment.
            const std::filesystem::path file = TestingOpenMW::currentTestDirPath() / "viewpoint-test.cfg";
            {
                std::ofstream out(file);
                out << describeStanding(spot);
            }

            const std::vector<RtxTool::View> read = loadViews(file);

            ASSERT_EQ(read.size(), 1u);
            EXPECT_EQ(read.front().mPlace.mName, spot.mName);
            EXPECT_EQ(read.front().mPlace.mNote, spot.mNote);
            EXPECT_EQ(read.front().mPlace.mStand.mCell, spot.mStand.mCell);
            ASSERT_TRUE(read.front().mPlace.mStand.mEye.has_value());
            ASSERT_TRUE(read.front().mPlace.mStand.mLook.has_value());
            EXPECT_EQ(*read.front().mPlace.mStand.mEye, *spot.mStand.mEye);
            EXPECT_EQ(*read.front().mPlace.mStand.mLook, *spot.mStand.mLook);

            // **A place a hundred cells out comes back to the bit too**, written as the double it is: a float
            // steps by a sixteenth there, and would have written this x as -966934.4.
            RtxTool::Place far = spot;
            far.mStand.mEye = Misc::WorldPosition(-966934.37109375, 94475.6875, 8477.25);
            far.mStand.mLook = Misc::WorldPosition(-966934.33984375, 95475.6875, 8477.25);
            EXPECT_NE(describeBlock(far).find("pos = -966934.37109375, 94475.6875, 8477.25\n"
                                              "look = -966934.33984375, 95475.6875, 8477.25\n"),
                std::string::npos)
                << describeBlock(far);
            const std::filesystem::path farFile = TestingOpenMW::currentTestDirPath() / "viewpoint-far.cfg";
            {
                std::ofstream out(farFile);
                out << describeStanding(far);
            }
            const std::vector<RtxTool::View> farRead = loadViews(farFile);
            ASSERT_EQ(farRead.size(), 1u);
            EXPECT_EQ(farRead.front().mPlace.mStand.mEye, far.mStand.mEye);
            EXPECT_EQ(farRead.front().mPlace.mStand.mLook, far.mStand.mLook);

            // **Clear noon writes neither condition**, so a view pasted from an ordinary window is
            // still free to be measured under whatever a run names.
            EXPECT_FALSE(read.front().mPlace.mSky.mHour.has_value()) << describeBlock(spot);
            EXPECT_FALSE(read.front().mPlace.mSky.mWeather.has_value()) << describeBlock(spot);
            EXPECT_FALSE(read.front().mPlace.mSky.mAir.has_value()) << "no air was known, so none is fixed";

            // **And anything else writes both**, because the light is most of what the frame is: a
            // block pasted from a window flown at dawn in a storm has to bring both with it.
            //
            // **And the air where one is known, to the bit**: ten hours in, which no float holds, and
            // a drift no float holds either.
            RtxTool::Place dawn = spot;
            dawn.mSky.mHour = 6.5f;
            dawn.mSky.mWeather = Rtx::Weather::Thunderstorm;
            dawn.mSky.mAir = Rtx::AirClock{ .mSky = { .mSeconds = 36000.123456789, .mCloudScroll = 3.9999998f },
                .mCarried = osg::Vec2d(-123456.78901234, 0.1) };

            const std::filesystem::path second = TestingOpenMW::currentTestDirPath() / "viewpoint-dawn.cfg";
            {
                std::ofstream out(second);
                out << describeSpot(dawn) << describeBlock(dawn);
            }

            const std::vector<RtxTool::View> back = loadViews(second);

            ASSERT_EQ(back.size(), 1u);
            ASSERT_TRUE(back.front().mPlace.mSky.mHour.has_value());
            EXPECT_EQ(*back.front().mPlace.mSky.mHour, 6.5f);
            ASSERT_TRUE(back.front().mPlace.mSky.mWeather.has_value());
            EXPECT_EQ(*back.front().mPlace.mSky.mWeather, Rtx::Weather::Thunderstorm);
            ASSERT_TRUE(back.front().mPlace.mSky.mAir.has_value());
            EXPECT_EQ(back.front().mPlace.mSky.mAir->mSky.mSeconds, dawn.mSky.mAir->mSky.mSeconds);
            EXPECT_EQ(back.front().mPlace.mSky.mAir->mSky.mCloudScroll, dawn.mSky.mAir->mSky.mCloudScroll);
            EXPECT_EQ(back.front().mPlace.mSky.mAir->mCarried, dawn.mSky.mAir->mCarried);
            EXPECT_TRUE(read.front().mPlace.mStand.mLamps) << "a lit place writes no lamps";

            // **A place with its lamps off writes so**, or a window flown without them pastes a
            // view that measures them.
            RtxTool::Place unlit = spot;
            unlit.mStand.mLamps = false;
            const std::filesystem::path third = TestingOpenMW::currentTestDirPath() / "viewpoint-unlit.cfg";
            {
                std::ofstream out(third);
                out << describeBlock(unlit);
            }
            const std::vector<RtxTool::View> dark = loadViews(third);
            ASSERT_EQ(dark.size(), 1u);
            EXPECT_FALSE(dark.front().mPlace.mStand.mLamps);
            EXPECT_TRUE(dark.front().mPlace.mStand.mArms.empty()) << "an unarmed place writes no arms";

            // **An armed place writes its weapon**, or a window flown with it pastes a view that
            // measures the world alone.
            RtxTool::Place armed = spot;
            armed.mStand.mArms = "iron longsword";
            const std::filesystem::path fourth = TestingOpenMW::currentTestDirPath() / "viewpoint-armed.cfg";
            {
                std::ofstream out(fourth);
                out << describeBlock(armed);
            }
            const std::vector<RtxTool::View> held = loadViews(fourth);
            ASSERT_EQ(held.size(), 1u);
            EXPECT_EQ(held.front().mPlace.mStand.mArms, "iron longsword");
        }

        /// A window opened by `--cell` has no view to replace: `stopFor` names the stop after the cell, and
        /// the block opens under a slug of that. It still has to load: an id the file cannot take, or a
        /// missing note line the parser treats as a missing field, would make the printed block unpasteable
        /// exactly where there is nothing to paste over.
        TEST(RtxViewpointTest, aWindowOpenedWithoutAViewStillPrintsOne)
        {
            RtxTool::Place bare = makeSpot();
            bare.mName.clear();
            bare.mNote.clear();
            const RtxTool::Stop spot = stopFor(RtxTool::View{ .mPlace = bare }, PlaceSky{ .mDay = 0 });

            const std::string block = describeBlock(spot.mPlace);
            EXPECT_EQ(block.find("[balmora-guild-of-mages]"), 0u) << block;

            // **The stop's name is the cell's with nothing a hash row or a file name cannot hold**:
            // `Balmora, Guild of Mages` as it is but the comma, and `-2,-9` keeping its signs, which
            // the slug's `2-9` shares with `2,9`.
            EXPECT_EQ(spot.mPlace.mName, "Balmora_ Guild of Mages");
            RtxTool::Place exterior = bare;
            exterior.mStand.mCell = CellAddress("-2,-9");
            EXPECT_EQ(stopFor(RtxTool::View{ .mPlace = exterior }, PlaceSky{ .mDay = 0 }).mPlace.mName, "-2_-9");
            exterior.mStand.mCell = CellAddress("Sadrith Mora, Wolverine Hall: Mage's Guild");
            EXPECT_EQ(stopFor(RtxTool::View{ .mPlace = exterior }, PlaceSky{ .mDay = 0 }).mPlace.mName,
                "Sadrith Mora_ Wolverine Hall_ Mage's Guild");
            EXPECT_EQ(block.find("note ="), std::string::npos) << "an empty note is left out, not written blank";

            const std::filesystem::path file = TestingOpenMW::currentTestDirPath() / "viewpoint-unnamed.cfg";
            {
                std::ofstream out(file);
                out << describeSpot(spot.mPlace) << block;
            }

            const std::vector<RtxTool::View> read = loadViews(file);

            ASSERT_EQ(read.size(), 1u);
            EXPECT_EQ(read.front().mPlace.mName, "balmora-guild-of-mages");
            EXPECT_EQ(read.front().mPlace.mNote, "");
            EXPECT_EQ(read.front().mPlace.mStand.mCell, spot.mPlace.mStand.mCell);
        }

        /// The title's note: the weather and the clock, and the weather crossing in while one is,
        /// so a key that asked for a change is answered in the second and not a minute later.
        TEST(RtxViewpointTest, theTitleNoteSaysWhatIsCrossingIn)
        {
            std::array<char, 48> room{};

            // 14.75 is exact in a float: three quarters past two.
            EXPECT_EQ(writeSkyNote(room, { .mWeather = "Thunderstorm", .mHour = 14.75f }), "Thunderstorm, 14:45");

            // Cut down rather than rounded, so a hundred means arrived: 0.375 is 37.
            EXPECT_EQ(writeSkyNote(
                          room, { .mWeather = "Clear", .mArriving = "Overcast", .mCrossed = 0.375f, .mHour = 14.75f }),
                "Clear \u2192 Overcast 37%, 14:45");

            // The same minute the block spells: 17.2499 is a hair before quarter past, which the
            // block rounds to 17:15 and a clock cut down would have read as 17:14.
            EXPECT_EQ(writeSkyNote(room, { .mWeather = "Ashstorm", .mHour = 17.2499f }), "Ashstorm, 17:15");
            EXPECT_EQ(RtxTool::describeHour(17.2499f), "17:15");

            // The longest note there is fits the room a session keeps, with room to spare.
            const std::string_view longest = writeSkyNote(
                room, { .mWeather = "Thunderstorm", .mArriving = "Blizzard", .mCrossed = 1.0f, .mHour = 23.99f });
            EXPECT_EQ(longest, "Thunderstorm \u2192 Blizzard 100%, 23:59");
            EXPECT_EQ(longest.size(), 37u);
        }

        /// **The keys spell an hour as the harness does.** `sky.lua` answers a key with the hour it
        /// wrote, and the window's title spells the same hour, so the two are held to one answer
        /// where they could part: at each half minute of the day, as a float the world's
        /// `gamehour` holds, and a float either side of it. The Lua reads the float widened, as
        /// the game hands a script its globals.
        TEST(RtxViewpointTest, theKeysSpellAnHourAsTheHarnessDoes)
        {
            sol::state lua;
            lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string);
            const sol::table spelling
                = lua.script_file(Files::pathToUnicodeString(std::filesystem::path{ OPENMW_PROJECT_SOURCE_DIR }
                    / "files" / "rtx" / "vfs" / "scripts" / "rtx" / "hour.lua"));
            const sol::function describe = spelling["describe"];

            std::size_t parted = 0;
            for (std::int32_t minute = 0; minute < 24 * 60; ++minute)
            {
                const float half = (static_cast<float>(minute) + 0.5f) / 60.0f;
                for (const float hour : { std::nextafter(half, 0.0f), half, std::nextafter(half, 24.0f) })
                {
                    const std::string fromLua = describe(static_cast<double>(hour));
                    if (fromLua != RtxTool::describeHour(hour) && parted++ < 4)
                        ADD_FAILURE() << "at " << hour << ": " << fromLua << " against " << RtxTool::describeHour(hour);
                }
            }
            EXPECT_EQ(parted, 0u);
            EXPECT_EQ(describe(17.2499).get<std::string>(), "17:15");
        }

        /// **The title names the upscaler a frame passes through**: none where nothing upscales,
        /// whichever upscaler the choice came to, and the one it came to at every mode that upscales,
        /// `native` among them.
        TEST(RtxViewpointTest, theTitleNamesTheUpscalerAFramePassesThrough)
        {
            const auto shown = [](const Rtx::Upscale mode, const Rtx::UpscalerChoice upscaler) {
                return RtxTool::describeUpscaler(Rtx::RenderProfile{ .mUpscale = mode, .mUpscaler = upscaler });
            };
            EXPECT_EQ(shown(Rtx::Upscale::Off, Rtx::UpscalerChoice::Fsr), "no");
            EXPECT_EQ(shown(Rtx::Upscale::Off, Rtx::UpscalerChoice::Dlss), "no");
            EXPECT_EQ(shown(Rtx::Upscale::Quality, Rtx::UpscalerChoice::Fsr), "fsr");
            EXPECT_EQ(shown(Rtx::Upscale::Quality, Rtx::UpscalerChoice::Dlss), "dlss");
            EXPECT_EQ(shown(Rtx::Upscale::Native, Rtx::UpscalerChoice::Dlss), "dlss");
        }

    }
}
