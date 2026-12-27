#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/rtx/support/refusal.hpp>
#include <apps/rtxtool/line/harnessfolder.hpp>
#include <apps/rtxtool/line/verbs.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/expectations.hpp>
#include <apps/rtxtool/model/viewfile.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/worldposition.hpp>
#include <components/rtx/common/shaderset.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/rtx/world/weather.hpp>
#include <components/rtxvulkan/createrenderer.hpp>
#include <components/testing/util.hpp>

namespace RtxTool
{
    namespace
    {
        /// The suites `text` holds, read as the suite file is.
        std::vector<BenchSuite> suitesOf(const std::string& text)
        {
            std::istringstream in(text);
            return readSuites(BlockFile(in, "benches.cfg"));
        }

        TEST(RtxBenchSuiteTest, aSuiteFileIsSectionsOfViewNames)
        {
            const std::vector<BenchSuite> suites = suitesOf(
                "[quick]\n"
                "note = two of them\n"
                "views = balmora, vivec\n"
                "settled = false\n"
                "reach = 30\n"
                "\n"
                "[one]\n"
                "views = arkngthand\n");
            ASSERT_EQ(suites.size(), 2u);

            const BenchSuite* quick = findSuite(suites, "quick");
            ASSERT_NE(quick, nullptr);
            EXPECT_EQ(quick->mNote, "two of them");
            EXPECT_EQ(quick->mViews, (std::vector<std::string>{ "balmora", "vivec" }));
            EXPECT_EQ(quick->mSettled, std::optional(false)) << "a suite that times the streaming path says so";
            EXPECT_EQ(quick->mReach, std::optional(30.0f)) << "one that stands the farthest reach";

            const BenchSuite* one = findSuite(suites, "one");
            ASSERT_NE(one, nullptr);
            EXPECT_EQ(one->mViews, (std::vector<std::string>{ "arkngthand" }));
            EXPECT_TRUE(one->mNote.empty()) << "a note is optional";
            EXPECT_EQ(one->mSettled, std::nullopt) << "and so is settled, which the frame clock then decides";
            EXPECT_EQ(one->mReach, std::nullopt) << "and the reach, which the run's settings then decide";

            EXPECT_EQ(findSuite(suites, "nothing"), nullptr);
        }

        /// A suite with no views in it, and a field nobody defined.
        ///
        /// **Both throw rather than being skipped.** A profiling run costs minutes, and the two ways
        /// to waste them are a suite that silently runs nothing and a typo that silently drops a
        /// place out of the list.
        TEST(RtxBenchSuiteTest, aMalformedSuiteSaysSoRatherThanRunningNothing)
        {
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { suitesOf("[empty]\nnote = nothing here\n"); }),
                "benches.cfg:1: suite \"empty\" names no views")
                << "a suite naming no views";
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { suitesOf("[typo]\nveiws = balmora\n"); }),
                "benches.cfg:2: a suite has no field called \"veiws\"")
                << "a field nobody defined";
            // A reach past the 30 cells `Rtx::LandReach::sMostCells` takes, and one under nought.
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { suitesOf("[far]\nviews = vivec\nreach = 30.5\n"); }),
                "benches.cfg:3: reach \"30.5\" is past the 30 cells a reach takes");
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { suitesOf("[near]\nviews = vivec\nreach = -1\n"); }),
                "benches.cfg:3: reach \"-1\" is not a reach of nought or more cells");
            // The rest is the system's own words for the file it could not open.
            const std::filesystem::path missing = TestingOpenMW::currentTestDirPath() / "no-such-suites.cfg";
            EXPECT_TRUE(Rtx::Testing::refusalOf([&] {
                loadSuites(missing);
            }).starts_with("cannot read " + Files::pathToUnicodeString(missing) + ": "))
                << "a file that is not there";
        }

        /// Every place the shipped suites name is a place the shipped views file has.
        ///
        /// **The one way this pair can be wrong that nothing else catches**: a view renamed in `views.cfg`
        /// leaves `benches.cfg` naming something that no longer exists, found by the run somebody started
        /// and walked away from. **Read where the build put them**: the harness's folder, which holds its
        /// scripts and its shader sets, apart from the resources an install carries.
        TEST(RtxBenchSuiteTest, everySuiteNamesViewsThatExist)
        {
            const std::filesystem::path harness = harnessDirectory();
            EXPECT_TRUE(std::filesystem::is_regular_file(keysDirectory() / "rtxtool.omwscripts"));
            // **A verb that measures reads the modules the game compiles in**, and every other counts: `bench`
            // and `film` time the game's kernels, and the rest are where a NaN is found. Each set is named after
            // its folder in the harness's, which its driver cache is named after.
            const std::array<std::pair<Verb, bool>, static_cast<std::size_t>(Verb::Count)> counts{ {
                { Verb::Info, true },
                { Verb::Scene, true },
                { Verb::Shot, true },
                { Verb::View, true },
                { Verb::Bench, false },
                { Verb::Check, true },
                { Verb::Film, false },
                { Verb::Noise, true },
                { Verb::Tour, true },
            } };
            for (std::size_t at = 0; at < counts.size(); ++at)
                EXPECT_EQ(static_cast<std::size_t>(counts[at].first), at) << "a verb this table has no row for";
            for (const auto& [verb, census] : counts)
            {
                for (const bool source : { false, true })
                {
                    const HarnessShaders shaders(verb, source, {});
                    const Rtx::ShaderSet& set = shaders.getSet();
                    EXPECT_FALSE(set.mModules.empty()) << shaders.getName();
                    EXPECT_EQ(set.mCensus, census) << verbName(verb);
                    EXPECT_EQ(set.mModules.data() == Rtx::shippedVulkanShaders().mModules.data(), !source && !census)
                        << shaders.getName();
                    EXPECT_EQ(shaders.getName(),
                        census ? (source ? "shaders-census-source" : "shaders-census")
                               : (source ? "shaders-source" : "shaders"));
                    EXPECT_TRUE(std::filesystem::is_directory(harness / shaders.getName())) << shaders.getName();
                }
            }

            const std::vector<RtxTool::View> views = loadViews(viewsFile());
            const std::vector<BenchSuite> suites = loadSuites(suitesFile());

            EXPECT_NE(findSuite(suites, "default"), nullptr) << "`bench` with no arguments runs [default]";

            for (const BenchSuite& suite : suites)
                for (const std::string& name : suite.mViews)
                    EXPECT_NE(findView(views, name), nullptr)
                        << "suite \"" << suite.mName << "\" names \"" << name << "\", which views.cfg has not got";

            // And what each mod list's tour names as known (`--expected`), read whole: the repack's four, and
            // none the PBR profile's, whose file its tour's task still names.
            EXPECT_EQ(Expectations::load(expectationsFile("mfr")).getEntries().size(), 4u);
            EXPECT_TRUE(Expectations::load(expectationsFile("pbr")).getEntries().empty());
        }

        /// **A run reads its shaders from a folder it names** (`--shaders`), a set another tree's build wrote, with
        /// no build of this binary: named after its folder, which its driver cache is named after, and counting
        /// nothing. Not beside the build's own set with its source, and not for a verb that counts what its
        /// shaders store, whose modules a plain set's are not.
        TEST(RtxHarnessFolderTest, aRunReadsItsShadersFromTheFolderItNames)
        {
            const std::filesystem::path folder(OPENMW_RTX_SHADER_DIR);
            const HarnessShaders named(Verb::Bench, false, folder);
            EXPECT_EQ(named.getName(), Files::pathToUnicodeString(folder.filename()));
            EXPECT_FALSE(named.getSet().mModules.empty());
            EXPECT_FALSE(named.getSet().mCensus);

            EXPECT_EQ(Rtx::Testing::refusalOf([&] { const HarnessShaders both(Verb::Bench, true, folder); }),
                "--shaders names a set, and --shader-source the build's own with its source");
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { const HarnessShaders counted(Verb::Shot, false, folder); }),
                "--shaders names a set that counts nothing, and this verb reads the census's modules");
        }
    }

    namespace
    {
        /// The views `text` holds, read as the view file is.
        std::vector<RtxTool::View> viewsOf(const std::string_view text)
        {
            std::istringstream in{ std::string(text) };
            return readViews(BlockFile(in, "views.cfg"));
        }

        /// A route resolves to the coordinates of the view it names, and both halves are required.
        ///
        /// **The destination is copied at load and never looked up again**, so this is the one place
        /// that can get the pairing wrong — and getting it wrong flies the camera somewhere else,
        /// which a benchmark reports as a different number rather than as an error.
        TEST(RtxViewsTest, aRouteTakesItsDestinationFromTheViewItNames)
        {
            const std::vector<RtxTool::View> read = viewsOf(R"(
[start]
cell = -3,-2
pos = 100, 200, 300
look = 100, 300, 300
to = finish
speed = 1500

[finish]
cell = -1,-2
pos = 8292, 200, 700
look = 8292, 300, 700
)");

            ASSERT_EQ(read.size(), std::size_t{ 2 });
            const RtxTool::View* start = findView(read, "start");
            ASSERT_NE(start, nullptr);
            ASSERT_TRUE(start->mRoute.has_value());

            // The destination view is resolved when the file is read, so what a route carries is
            // where it ends rather than the name of a place to look up later.
            EXPECT_EQ(start->mRoute->mTo, Misc::WorldPosition(8292.0, 200.0, 700.0));
            EXPECT_EQ(start->mRoute->mLookTo, Misc::WorldPosition(8292.0, 300.0, 700.0));
            EXPECT_EQ(start->mRoute->mSpeed, 1500.0f);

            // The destination is an ordinary view and goes nowhere itself.
            const RtxTool::View* finish = findView(read, "finish");
            ASSERT_NE(finish, nullptr);
            EXPECT_FALSE(finish->mRoute.has_value());
        }

        /// Every way of half-writing a route is a refusal rather than a camera that stands still.
        TEST(RtxViewsTest, aHalfWrittenRouteIsRefused)
        {
            constexpr std::string_view sEnd = "\n[finish]\ncell = -1,-2\npos = 8292, 0, 0\nlook = 8292, 100, 0\n";

            EXPECT_EQ(Rtx::Testing::refusalOf(
                          [&] { viewsOf(std::string("[start]\ncell = -3,-2\nto = finish\n") + std::string(sEnd)); }),
                "views.cfg:3: view \"start\" flies to \"finish\" at no speed")
                << "a destination with no speed";

            EXPECT_EQ(Rtx::Testing::refusalOf([&] { viewsOf("[start]\ncell = -3,-2\nspeed = 1500\n"); }),
                "views.cfg:3: view \"start\" names a speed but nowhere to go")
                << "a speed with nowhere to go";

            EXPECT_EQ(Rtx::Testing::refusalOf([&] { viewsOf("[start]\ncell = -3,-2\nto = nowhere\nspeed = 1500\n"); }),
                "views.cfg:3: view \"start\" flies to \"nowhere\", which is not a view")
                << "a destination that is not a view";

            EXPECT_EQ(Rtx::Testing::refusalOf([&] {
                viewsOf("[start]\ncell = -3,-2\nto = finish\nspeed = 1500\n\n[finish]\ncell = -1,-2\n");
            }),
                "views.cfg:3: view \"start\" flies to \"finish\", which names no pos and look of its own to arrive at")
                << "a destination with no coordinates of its own to arrive at";

            EXPECT_EQ(Rtx::Testing::refusalOf([&] {
                viewsOf(std::string("[start]\ncell = -3,-2\nto = finish\nspeed = -1\n") + std::string(sEnd));
            }),
                "views.cfg:4: speed \"-1\" is not a positive number of units a second")
                << "a speed that goes backwards";

            EXPECT_EQ(Rtx::Testing::refusalOf([&] {
                viewsOf(std::string("[start]\ncell = -3,-2\nto = finish\nspeed = quickly\n") + std::string(sEnd));
            }),
                "views.cfg:4: speed \"quickly\" is not a number")
                << "a speed that is not a number";
        }

        /// A place says what it is looked at under, and takes where it stands from another place.
        ///
        /// **The pair is the point.** A dawn row and a noon row of one camera mean something beside
        /// each other only where the camera is identical by construction — coordinates copied by
        /// hand drift the first time either is moved, and the pair then reads two cameras as a
        /// difference the hour made.
        TEST(RtxViewsTest, aPlaceFixesItsConditionsAndTakesItsCameraFromWhatItIsLike)
        {
            const std::vector<RtxTool::View> read = viewsOf(R"(
[ship]
cell = -2,-9
pos = 100, 200, 300
look = 100, 300, 300

[ship-dawn]
like = ship
hour = 6.5

[ship-overcast]
like = ship
weather = Overcast

[ship-dusk-from-the-mast]
like = ship
pos = 100, 200, 900
hour = 19.25

[ship-unlit]
like = ship
lamps = false

[ship-armed]
like = ship
arms = iron longsword
)");

            ASSERT_EQ(read.size(), std::size_t{ 6 });

            // A place that fixes nothing keeps both conditions absent, which is what lets a run name
            // them.
            const RtxTool::View* noon = findView(read, "ship");
            ASSERT_NE(noon, nullptr);
            EXPECT_FALSE(noon->mPlace.mSky.mHour.has_value());
            EXPECT_FALSE(noon->mPlace.mSky.mWeather.has_value());

            const RtxTool::View* dawn = findView(read, "ship-dawn");
            ASSERT_NE(dawn, nullptr);
            ASSERT_TRUE(dawn->mPlace.mSky.mHour.has_value());
            EXPECT_EQ(*dawn->mPlace.mSky.mHour, 6.5f);

            // **The two conditions are independent**: an hour fixed leaves the sky free and a sky
            // fixed leaves the hour free, so a place may name either alone.
            EXPECT_FALSE(dawn->mPlace.mSky.mWeather.has_value());

            const RtxTool::View* overcast = findView(read, "ship-overcast");
            ASSERT_NE(overcast, nullptr);
            ASSERT_TRUE(overcast->mPlace.mSky.mWeather.has_value());
            ASSERT_TRUE(overcast->mPlace.mStand.mEye.has_value());
            EXPECT_EQ(*overcast->mPlace.mSky.mWeather, Rtx::Weather::Overcast);
            EXPECT_FALSE(overcast->mPlace.mSky.mHour.has_value());
            EXPECT_EQ(*overcast->mPlace.mStand.mEye, Misc::WorldPosition(100.0, 200.0, 300.0));

            // The whole camera, taken rather than restated.
            EXPECT_EQ(dawn->mPlace.mStand.mCell.getSpelling(), "-2,-9");
            ASSERT_TRUE(dawn->mPlace.mStand.mEye.has_value());
            ASSERT_TRUE(dawn->mPlace.mStand.mLook.has_value());
            EXPECT_EQ(*dawn->mPlace.mStand.mEye, Misc::WorldPosition(100.0, 200.0, 300.0));
            EXPECT_EQ(*dawn->mPlace.mStand.mLook, Misc::WorldPosition(100.0, 300.0, 300.0));

            // **What a borrower states itself is kept**, so a place may sit somewhere else under
            // the same cell and the same view of it.
            const RtxTool::View* mast = findView(read, "ship-dusk-from-the-mast");
            ASSERT_NE(mast, nullptr);
            ASSERT_TRUE(mast->mPlace.mStand.mEye.has_value());
            EXPECT_EQ(*mast->mPlace.mStand.mEye, Misc::WorldPosition(100.0, 200.0, 900.0))
                << "its own position was overwritten";
            EXPECT_EQ(*mast->mPlace.mStand.mLook, Misc::WorldPosition(100.0, 300.0, 300.0))
                << "the look it did not state";
            EXPECT_EQ(mast->mPlace.mStand.mCell.getSpelling(), "-2,-9");

            // **The lamps light a place unless it says they do not**, and a likeness does not take
            // that from the place it is like.
            EXPECT_TRUE(noon->mPlace.mStand.mLamps);
            const RtxTool::View* unlit = findView(read, "ship-unlit");
            ASSERT_NE(unlit, nullptr);
            EXPECT_FALSE(unlit->mPlace.mStand.mLamps);
            EXPECT_TRUE(dawn->mPlace.mStand.mLamps);

            // **A place is seen through the body's own eye only where it says so**, by the weapon's
            // id as written, spaces and all.
            EXPECT_TRUE(noon->mPlace.mStand.mArms.empty());
            const RtxTool::View* armed = findView(read, "ship-armed");
            ASSERT_NE(armed, nullptr);
            EXPECT_EQ(armed->mPlace.mStand.mArms, "iron longsword");
            EXPECT_EQ(*armed->mPlace.mStand.mEye, Misc::WorldPosition(100.0, 200.0, 300.0));
        }

        /// Every way of writing a condition or a likeness wrong is a refusal.
        ///
        /// A view that quietly stood at another hour, under another sky, or in another place would
        /// report a number against a frame nobody asked for — which is the failure this whole file
        /// exists to stop.
        TEST(RtxViewsTest, aConditionOrALikenessThatCannotBeMeantIsRefused)
        {
            constexpr std::string_view sShip = "[ship]\ncell = -2,-9\npos = 1, 2, 3\nlook = 1, 9, 3\n";

            EXPECT_EQ(
                Rtx::Testing::refusalOf([&] { viewsOf(std::string(sShip) + "[dawn]\nlike = ship\nhour = dawn\n"); }),
                "views.cfg:7: hour \"dawn\" is not a number")
                << "an hour that is not a number";

            // **The whole of the field, so a number with a letter after it is a typo and not an
            // hour.** A view that stood at six because `6h` began with a six would report a figure
            // against a frame nobody asked for.
            EXPECT_EQ(
                Rtx::Testing::refusalOf([&] { viewsOf(std::string(sShip) + "[dawn]\nlike = ship\nhour = 6h\n"); }),
                "views.cfg:7: hour \"6h\" is not a number")
                << "an hour with a letter after it";

            EXPECT_EQ(
                Rtx::Testing::refusalOf([&] { viewsOf(std::string(sShip) + "[dawn]\nlike = ship\nhour = 24\n"); }),
                "views.cfg:7: hour \"24\" is not from 0 up to but not including 24")
                << "an hour off the end of the clock";

            EXPECT_EQ(
                Rtx::Testing::refusalOf([&] { viewsOf(std::string(sShip) + "[dawn]\nlike = ship\nhour = -1\n"); }),
                "views.cfg:7: hour \"-1\" is not from 0 up to but not including 24")
                << "an hour before the day began";

            // Midnight and a moment before the next one are both hours of the day.
            EXPECT_NO_THROW(viewsOf(std::string(sShip) + "[dark]\nlike = ship\nhour = 0\n"));
            EXPECT_NO_THROW(viewsOf(std::string(sShip) + "[late]\nlike = ship\nhour = 23.99\n"));

            // **A weather is one of the ten, in any case, as the game reads a weather's id**, and
            // refused at the file rather than at the frame, when the run has staged a cell for it.
            // It is kept as the content files spell it.
            EXPECT_EQ(Rtx::Testing::refusalOf(
                          [&] { viewsOf(std::string(sShip) + "[grim]\nlike = ship\nweather = Drizzle\n"); }),
                "views.cfg:7: weather \"Drizzle\" is none of the weathers the content files name")
                << "a weather that is none of the ten";

            const std::vector<RtxTool::View> lowered
                = viewsOf(std::string(sShip) + "[grim]\nlike = ship\nweather = overcast\n");
            ASSERT_EQ(lowered.size(), 2u);
            EXPECT_EQ(lowered[1].mPlace.mSky.mWeather, std::optional<Rtx::Weather>(Rtx::Weather::Overcast))
                << "a weather kept as the file spelled it";

            EXPECT_NO_THROW(viewsOf(std::string(sShip) + "[grim]\nlike = ship\nweather = Thunderstorm\n"));

            EXPECT_EQ(
                Rtx::Testing::refusalOf([&] { viewsOf(std::string(sShip) + "[unlit]\nlike = ship\nlamps = off\n"); }),
                "views.cfg:7: lamps \"off\" is not true or false")
                << "lamps that are not true or false";
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { viewsOf(std::string(sShip) + "[armed]\nlike = ship\narms =\n"); }),
                "views.cfg:7: arms \"\" names no weapon")
                << "arms that name no weapon";
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { viewsOf("[armed]\ncell = -2,-9\narms = iron longsword\n"); }),
                "views.cfg:1: view \"armed\" names arms but no pos")
                << "arms with no eye to see them through";

            EXPECT_EQ(Rtx::Testing::refusalOf([&] { viewsOf(std::string(sShip) + "[dawn]\nlike = nowhere\n"); }),
                "views.cfg:6: view \"dawn\" is like \"nowhere\", which is not a view")
                << "like a view that is not there";

            // **A camera written badly is refused by the view's name, and an empty one is written
            // badly.** Read as no camera, it stood the view outside its cell looking at the middle.
            const auto refusal = [](std::string_view text) {
                try
                {
                    viewsOf(text);
                }
                catch (const std::runtime_error& error)
                {
                    return std::string(error.what());
                }
                return std::string("nothing was refused");
            };
            EXPECT_TRUE(refusal("[ship]\ncell = -2,-9\npos = 1,2\n")
                    .ends_with(":3: pos \"1,2\" is not three numbers separated by commas"));
            EXPECT_TRUE(refusal("[ship]\ncell = -2,-9\nlook =\n")
                    .ends_with(":3: look \"\" is not three numbers separated by commas"));

            EXPECT_EQ(Rtx::Testing::refusalOf([&] { viewsOf("[dawn]\nlike = dawn\n"); }),
                "views.cfg:2: view \"dawn\" is like itself")
                << "like itself";

            // **"all" means every view, so no view may be called it**, and a list that names nothing
            // is refused rather than read as every view: `--views=,` ran the whole file.
            EXPECT_EQ(Rtx::Testing::refusalOf([&] { viewsOf("[all]\ncell = -2,-9\n"); }),
                "views.cfg:1: \"all\" names every view and may not name one")
                << "a view called all";
            const std::vector<RtxTool::View> two = viewsOf(std::string(sShip) + "[dawn]\nlike = ship\n");
            EXPECT_EQ(RtxTool::chooseViews(two, {}).error(), "nothing to visit: no view was named")
                << "a list that names nothing";
            const std::vector<RtxTool::View> every = RtxTool::chooseViews(two, { "all" }).value();
            ASSERT_EQ(every.size(), 2u);
            for (const RtxTool::View& view : every)
                EXPECT_EQ(view.mWhenAbsent, RtxTool::WhenAbsent::Skips)
                    << view.mPlace.mName << ": every view the content can show";
            const std::vector<RtxTool::View> named = RtxTool::chooseViews(two, { "dawn" }).value();
            ASSERT_EQ(named.size(), 1u);
            EXPECT_EQ(named[0].mWhenAbsent, RtxTool::WhenAbsent::Fails) << "a view somebody named";

            // The stop a view comes to is passed over on the view's own terms.
            EXPECT_EQ(stopFor(every[0], RtxTool::PlaceSky{}).mWhenAbsent, RtxTool::WhenAbsent::Skips);
            EXPECT_EQ(stopFor(named[0], RtxTool::PlaceSky{}).mWhenAbsent, RtxTool::WhenAbsent::Fails);
            EXPECT_EQ(RtxTool::chooseViews(two, { "ship", "dusk" }).error(),
                "no view is called \"dusk\"; --list-views prints them");
            EXPECT_EQ(RtxTool::chooseViews(two, { "dawn", "ship", "dawn" }).error(), "the view \"dawn\" is named twice")
                << "a view named twice, whose hashes the run would then refuse to read";

            // **The command line refuses by the same rules**, `checkHour`, `checkDay` and
            // `readWeather`, which is what these are.
            EXPECT_EQ(RtxTool::checkHour(24.0f).error(), "is not from 0 up to but not including 24");
            EXPECT_FALSE(RtxTool::checkHour(-0.01f).isOk());
            EXPECT_TRUE(RtxTool::checkHour(0.0f).isOk());
            EXPECT_TRUE(RtxTool::checkHour(23.99f).isOk());
            EXPECT_EQ(RtxTool::checkDay(-3).error(), "is before the first day");
            EXPECT_TRUE(RtxTool::checkDay(0).isOk());
            EXPECT_EQ(RtxTool::readWeather("Rian").error(), "is none of the weathers the content files name");
            EXPECT_EQ(RtxTool::readWeather("Rain").value(), Rtx::Weather::Rain);
            EXPECT_EQ(RtxTool::listWeathers(),
                "Clear, Cloudy, Foggy, Overcast, Rain, Thunderstorm, Ashstorm, Blight, Snow, Blizzard");

            EXPECT_EQ(Rtx::Testing::refusalOf(
                          [&] { viewsOf(std::string(sShip) + "[dawn]\nlike = ship\n[later]\nlike = dawn\n"); }),
                "views.cfg:8: view \"later\" is like \"dawn\", which is itself like another view; only a view that "
                "states its own place may be lent")
                << "a chain, which would make the order things are read in decide what a view is";
        }

        /// Which condition wins, which is the one rule every command that draws a view reads.
        ///
        /// **A settled place is what a run stands at, so neither condition is optional on it.** The
        /// file's own entry keeps its optionals, because a listing prints only what a view fixes.
        TEST(RtxViewsTest, theConditionOnTheCommandLineBeatsTheOneAPlaceFixes)
        {
            const RtxTool::View entry{
                .mPlace = { .mName = "dawn-deck",
                    .mNote = "a deck at dawn",
                    .mStand = { .mCell = CellAddress("Vivec, Foreign Quarter"),
                        .mEye = Misc::WorldPosition(1.0, 2.0, 3.0),
                        .mLook = Misc::WorldPosition(4.0, 5.0, 6.0) },
                    .mSky = { .mHour = 6.5f,
                        .mWeather = Rtx::Weather::Overcast,
                        .mAir = Rtx::AirClock{ .mSky = { .mSeconds = 100.0 } } } },
                .mRoute = RtxTool::Route{ .mTo = Misc::WorldPosition(7.0, 8.0, 9.0),
                    .mLookTo = Misc::WorldPosition(),
                    .mSpeed = 400.0f },
            };

            const RtxTool::View bare{ .mPlace = { .mStand = { .mCell = CellAddress("-2,-9") } } };

            const PlaceSky silent{ .mDay = 0 };
            const PlaceSky rain{ .mHour = 9.0f,
                .mDay = 0,
                .mWeather = Rtx::Weather::Rain,
                .mAir = Rtx::AirClock{ .mSky = { .mSeconds = 200.0 } } };

            // Neither says anything: noon under a clear sky, which is how a picture of a place is
            // taken, and the air wherever the run's frames carry it.
            EXPECT_EQ(stopFor(bare, silent).mPlace.mSky.mHour, sDefaultHour);
            EXPECT_EQ(stopFor(bare, silent).mPlace.mSky.mWeather, sDefaultWeather);
            EXPECT_FALSE(stopFor(bare, silent).mPlace.mSky.mAir.has_value());

            // Only the place: the place decides, which is what makes a view id one frame.
            EXPECT_EQ(stopFor(entry, silent).mPlace.mSky.mHour, 6.5f);
            EXPECT_EQ(stopFor(entry, silent).mPlace.mSky.mWeather, Rtx::Weather::Overcast);
            EXPECT_EQ(stopFor(entry, silent).mPlace.mSky.mAir->mSky.mSeconds, 100.0);

            // The command line, over a place that fixes one and over a place that does not.
            EXPECT_EQ(stopFor(entry, rain).mPlace.mSky.mHour, 9.0f);
            EXPECT_EQ(stopFor(entry, rain).mPlace.mSky.mWeather, Rtx::Weather::Rain);
            EXPECT_EQ(stopFor(entry, rain).mPlace.mSky.mAir->mSky.mSeconds, 200.0);
            EXPECT_EQ(stopFor(bare, rain).mPlace.mSky.mHour, 9.0f);
            EXPECT_EQ(stopFor(bare, rain).mPlace.mSky.mWeather, Rtx::Weather::Rain);
            EXPECT_EQ(stopFor(bare, rain).mPlace.mSky.mAir->mSky.mSeconds, 200.0);

            // And the three answers differ, so the rule is doing something.
            EXPECT_NE(stopFor(entry, silent).mPlace.mSky.mHour, stopFor(entry, rain).mPlace.mSky.mHour);
            EXPECT_NE(stopFor(bare, silent).mPlace.mSky.mHour, stopFor(entry, silent).mPlace.mSky.mHour);

            // Everything that is not a condition is the entry's, unchanged.
            const RtxTool::Stop settled = stopFor(entry, PlaceSky{ .mDay = 3 });
            EXPECT_EQ(settled.mPlace.mName, "dawn-deck");
            EXPECT_EQ(settled.mPlace.mNote, "a deck at dawn");
            EXPECT_EQ(settled.mPlace.mStand.mCell.getSpelling(), "Vivec, Foreign Quarter");
            EXPECT_EQ(settled.mPlace.mStand.mEye, entry.mPlace.mStand.mEye);
            EXPECT_EQ(settled.mPlace.mStand.mLook, entry.mPlace.mStand.mLook);
            EXPECT_EQ(settled.mPlace.mSky.mDay, 3);
            ASSERT_NE(settled.mSchedule.getRoute(), nullptr);
            EXPECT_EQ(settled.mSchedule.getRoute()->mSpeed, 400.0f);

            // **A view with no id of its own is named after its cell**, because a report row and a
            // hash file are keyed on the name and neither can be keyed on nothing: the comma, which a
            // hash row cannot hold, as `_`.
            EXPECT_EQ(stopFor(bare, silent).mPlace.mName, "-2_-9");
        }
    }
}
