#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Math>
#include <osg/Texture2D>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/derivedheaders.hpp>
#include <apps/components_tests/rtx/support/heldimages.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/misc/result.hpp>
#include <components/resource/bgsmfilemanager.hpp>
#include <components/resource/imagemanager.hpp>
#include <components/resource/niffilemanager.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/resource/sptfilemanager.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/environment/moonfaces.hpp>
#include <components/rtx/environment/skybuilder.hpp>
#include <components/rtx/environment/starmesh.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/refusals.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/world/cloudshell.hpp>
#include <components/rtx/world/moon.hpp>
#include <components/rtx/world/nightsky.hpp>
#include <components/rtx/world/skycontent.hpp>
#include <components/rtx/world/skylight.hpp>
#include <components/rtx/world/weather.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        /// A layer to hang a deck on, standing in for what the cloud mesh is read for. Morrowind's
        /// own comes to 0.711 tiles up at a curvature of 0.057; the numbers here are only distinct.
        const Rtx::CloudShell sShell{
            .mTiles = osg::Vec2f(0.75f, -0.75f), .mCurvature = 0.06f, .mRings = osg::Vec3f(1.0f, 1.5f, 2.0f)
        };

        /// The shipped meshes, and two weathers' sheets with a third naming the first's again: Clear's
        /// and Cloudy's are one file, which the sky holds once, and Overcast's is the other.
        SkySources sources()
        {
            SkySources sources{ .mClouds = VFS::Path::Normalized("meshes/sky_clouds_01.nif"),
                .mAtmosphere = VFS::Path::Normalized("meshes/sky_atmosphere.nif"),
                .mStars = VFS::Path::Normalized("meshes/sky_night_02.nif"),
                .mStarsFallback = VFS::Path::Normalized("meshes/sky_night_01.nif"),
                .mCloudSheets = {} };
            sources.mCloudSheets[static_cast<std::size_t>(Weather::Clear)] = "Tx_Sky_Clear.dds";
            sources.mCloudSheets[static_cast<std::size_t>(Weather::Cloudy)] = "Tx_Sky_Clear.dds";
            sources.mCloudSheets[static_cast<std::size_t>(Weather::Overcast)] = "Tx_Sky_Overcast.dds";
            return sources;
        }

        /// Where `textures.mSheets` holds clear's sheet and rain's, in the tests that push them.
        constexpr std::uint32_t sClear = 0;
        constexpr std::uint32_t sRain = 1;

        /// What a deck radiates, for the tests that are about everything else it carries. Two
        /// distinct colours, so a field written from the wrong one shows.
        const Rtx::DeckLight sLight{ .mLit = osg::Vec3f(0.5f, 0.6f, 0.7f), .mShadowed = osg::Vec3f(0.1f, 0.2f, 0.3f) };

        /// A share of the crossing is passed through, and one the reader should have cleaned is a
        /// broken contract: the builder is handed a share, never a content file's division, and
        /// `SkyReader::read` is the one place a NaN or an infinity becomes one.
        TEST(RtxSkyBuilderTest, aCloudBlendIsPassedThroughAndOneOutsideAShareIsAContractBroken)
        {
            SkyContent textures;
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_sky_clear.dds", .mTexture = TextureIndex(3) });
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_sky_rainy.dds", .mTexture = TextureIndex(5) });
            textures.mShell = sShell;

            const osg::Vec3f north(0.0f, 1.0f, 0.0f);
            const auto deck = [&](float blend) {
                return describeClouds(Rtx::CloudCrossing{ .mSheet = sClear,
                                          .mNext = sRain,
                                          .mBlend = blend,
                                          .mDirection = north,
                                          .mNextDirection = north,
                                          .mScroll = 0.0f },
                    sLight, textures);
            };

            EXPECT_EQ(deck(0.25f).mBlend, 0.25f);
            EXPECT_EQ(deck(0.0f).mBlend, 0.0f);
            EXPECT_EQ(deck(1.0f).mBlend, 1.0f);
            Testing::expectAssertDies(
                [&] { deck(std::numeric_limits<float>::quiet_NaN()); }, "a cloud blend the reader did not clean");
            Testing::expectAssertDies([&] { deck(7.0f); }, "a cloud blend the reader did not clean");
        }

        /// A weather the content files give no cloud texture has no deck, rather than a grey one.
        ///
        /// Ash and blight name none in the shipped fallbacks, and Solstheim's two name files the
        /// archives do not hold — and an unreadable texture is drawn as the stand-in, which is an
        /// opaque mid grey and over a deck is the entire sky.
        TEST(RtxSkyBuilderTest, aWeatherWithNoCloudTextureGetsNoDeck)
        {
            SkyContent textures;
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_sky_clear.dds", .mTexture = TextureIndex(3) });
            textures.mShell = sShell;

            EXPECT_EQ(textures.sheetNamed("tx_sky_clear.dds"), sClear);
            EXPECT_EQ(textures.sheetNamed(""), Rtx::sNoSheet) << "a weather that names none";
            EXPECT_EQ(textures.drawable(sClear + 7), nullptr) << "and an index past the sheets is not a lookup";

            // A name that did not open is held, so it is asked once, and draws nothing.
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_bm_sky_snow.dds" });
            EXPECT_EQ(textures.sheetNamed("tx_bm_sky_snow.dds"), 1u);
            EXPECT_EQ(textures.drawable(1), nullptr);

            const osg::Vec3f north(0.0f, 1.0f, 0.0f);
            const Rtx::Shaders::CloudDeck none = describeClouds(Rtx::CloudCrossing{ .mSheet = Rtx::sNoSheet,
                                                                    .mNext = Rtx::sNoSheet,
                                                                    .mBlend = 0.0f,
                                                                    .mDirection = north,
                                                                    .mNextDirection = north,
                                                                    .mScroll = 0.0f },
                sLight, textures);

            EXPECT_EQ(none.mOpacity, 0.0f) << "nothing to draw, said the way an interior says it";
            EXPECT_EQ(none.mTexture, Rtx::Shaders::NO_TEXTURE);

            // And a sky whose mesh gave up no shape has nowhere to hang one, whatever sheet the
            // weather names.
            SkyContent unhung = textures;
            unhung.mShell = Rtx::CloudShell{};
            EXPECT_EQ(describeClouds(Rtx::CloudCrossing{ .mSheet = sClear,
                                         .mNext = sClear,
                                         .mBlend = 0.0f,
                                         .mDirection = north,
                                         .mNextDirection = north,
                                         .mScroll = 0.0f },
                          sLight, unhung)
                          .mOpacity,
                0.0f);
        }

        /// A deck is lit by what stands over it, and its own body is what keeps the sun off its base.
        ///
        /// **The engine paints its deck and this one lights it.** `SkyManager::setWeather` adds an eighth to a
        /// display-encoded fog, which read as light is eight times the sky at night, so a painted deck arrived at
        /// midnight eight times the sky it covers. Lit, it is `CLOUD_TRANSMISSION` of whatever reaches it, and what a
        /// night shows of the paint is a term of its own (`nightCloudGlow`).
        ///
        /// A sun of 8, 4, 2 straight overhead, a sky mean of 0.4, 0.8, 1.2, and a moon a third of
        /// the way up delivering 0.4, 0.8, 1.2 to a face square to it:
        ///
        ///     sky   0.4 * 0.25                    = 0.1
        ///     sun   8 * 1 * 0.25 / pi             = 0.636620
        ///     moon  0.4 * 0.5 * 0.25 / pi         = 0.015915
        ///
        /// so red comes to 0.752535 lit and 0.1 shadowed, and the other two follow their own terms.
        TEST(RtxSkyBuilderTest, aDeckIsLitByWhatStandsOverIt)
        {
            const osg::Vec3f skyMean(0.4f, 0.8f, 1.2f);

            Rtx::Sun sun;
            sun.mPosition = osg::Vec3f(0.0f, 0.0f, 1.0f);
            sun.mIrradiance = osg::Vec3f(8.0f, 4.0f, 2.0f);

            std::array<Rtx::MoonPlacement, 2> moons{};
            moons[0].mDirection = osg::Vec3f(0.0f, std::sqrt(0.75f), 0.5f);
            moons[0].mIrradiance = osg::Vec3f(0.4f, 0.8f, 1.2f);

            const Rtx::DeckLight day = Rtx::deckLight(sun, skyMean, moons);

            EXPECT_NEAR(day.mShadowed.x(), 0.1f, 1.0e-6f);
            EXPECT_NEAR(day.mShadowed.y(), 0.2f, 1.0e-6f);
            EXPECT_NEAR(day.mShadowed.z(), 0.3f, 1.0e-6f);

            EXPECT_NEAR(day.mLit.x(), 0.752535f, 1.0e-5f);
            EXPECT_NEAR(day.mLit.y(), 0.550141f, 1.0e-5f);
            EXPECT_NEAR(day.mLit.z(), 0.506901f, 1.0e-5f);

            // **At night the two differ by the moons alone**, which is the case the whole change is
            // for: no sun over the layer, and a deck that is a quarter of the sky it hides.
            sun.mIrradiance = osg::Vec3f();
            const Rtx::DeckLight night = Rtx::deckLight(sun, skyMean, moons);

            EXPECT_EQ(night.mShadowed, day.mShadowed);
            EXPECT_NEAR(night.mLit.x() - night.mShadowed.x(), 0.015915f, 1.0e-5f);

            // **A moon painted red lights the deck red**, as it lights the ground: green and blue go
            // with the paint, 0.8 * 0.5 * 0.25 / pi = 0.031831 of green before it.
            EXPECT_NEAR(night.mLit.y() - night.mShadowed.y(), 0.031831f, 1.0e-5f);
            moons[0].mPaint = osg::Vec3f(1.0f, 0.0f, 0.0f);
            const Rtx::DeckLight red = Rtx::deckLight(sun, skyMean, moons);
            EXPECT_NEAR(red.mLit.x() - red.mShadowed.x(), 0.015915f, 1.0e-5f);
            EXPECT_EQ(red.mLit.y(), red.mShadowed.y());
            EXPECT_EQ(red.mLit.z(), red.mShadowed.z());
            moons[0].mPaint = osg::Vec3f(1.0f, 1.0f, 1.0f);

            // A moon under the horizon delivers nothing to a layer over it, and needs no test of its
            // own to say so — the cosine does it.
            moons[0].mDirection = osg::Vec3f(0.0f, std::sqrt(0.75f), -0.5f);
            const Rtx::DeckLight down = Rtx::deckLight(sun, skyMean, moons);

            EXPECT_EQ(down.mLit, down.mShadowed);
            EXPECT_EQ(down.mShadowed, day.mShadowed);
        }

        /// The shape the deck hangs on is the mesh's, and it is passed through untouched.
        TEST(RtxSkyBuilderTest, theLayersOwnShapeReachesTheShader)
        {
            SkyContent textures;
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_sky_clear.dds", .mTexture = TextureIndex(3) });
            textures.mShell = sShell;

            const osg::Vec3f north(0.0f, 1.0f, 0.0f);
            const Rtx::Shaders::CloudDeck deck = describeClouds(Rtx::CloudCrossing{ .mSheet = sClear,
                                                                    .mNext = sClear,
                                                                    .mBlend = 0.0f,
                                                                    .mDirection = north,
                                                                    .mNextDirection = north,
                                                                    .mScroll = 0.0f },
                sLight, textures);

            EXPECT_EQ(deck.mCurvature, sShell.mCurvature);
            EXPECT_EQ(deck.mRings, sShell.mRings);

            // The mesh's height in tiles reaches the shader as a tile's own width, which is what a
            // chosen altitude turns it into — and it keeps the mesh's sign, because the sheet's `v`
            // runs the other way and dropping that mirrors every cloud.
            EXPECT_EQ(deck.mPerTile, sShell.mTiles / Rtx::sCloudAltitude);
            EXPECT_EQ(deck.mAltitude, Rtx::sCloudAltitude);
            EXPECT_LT(deck.mPerTile.y(), 0.0f);
        }

        /// Each sheet is turned by its own weather's storm, and the turn is the storm itself.
        ///
        /// **The engine turns each of its two cloud meshes separately**, so a transition into an
        /// ashstorm drives the sheet ahead off Red Mountain while the one overhead still runs due
        /// north. Turning a crossing back by that angle wants its cosine and its sine, and for a
        /// unit direction measured from north those are the direction's own two components,
        /// swapped — so no angle is taken and none is undone.
        TEST(RtxSkyBuilderTest, eachSheetIsTurnedByItsOwnWeathersStorm)
        {
            SkyContent textures;
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_sky_clear.dds", .mTexture = TextureIndex(3) });
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_sky_rainy.dds", .mTexture = TextureIndex(5) });
            textures.mShell = sShell;

            const osg::Vec3f north(0.0f, 1.0f, 0.0f);
            const osg::Vec3f east(1.0f, 0.0f, 0.0f);

            const Rtx::Shaders::CloudDeck deck = describeClouds(Rtx::CloudCrossing{ .mSheet = sClear,
                                                                    .mNext = sRain,
                                                                    .mBlend = 0.5f,
                                                                    .mDirection = north,
                                                                    .mNextDirection = east,
                                                                    .mScroll = 0.0f },
                sLight, textures);

            EXPECT_EQ(deck.mBearing, osg::Vec2f(1.0f, 0.0f)) << "due north is no turn at all";
            EXPECT_EQ(deck.mNextBearing, osg::Vec2f(0.0f, 1.0f)) << "and due east is a quarter of one";

            // **A direction nobody stated is zero, and a bearing of zero collapses the whole sheet
            // onto one texel.** `WeatherResult` names the weather ahead's storm only while one is
            // arriving, and leaves the field where the last transition left it otherwise.
            const Rtx::Shaders::CloudDeck settled = describeClouds(Rtx::CloudCrossing{ .mSheet = sClear,
                                                                       .mNext = sRain,
                                                                       .mBlend = 0.5f,
                                                                       .mDirection = north,
                                                                       .mNextDirection = osg::Vec3f(),
                                                                       .mScroll = 0.0f },
                sLight, textures);

            EXPECT_EQ(settled.mNextBearing, osg::Vec2f(1.0f, 0.0f)) << "which reads as due north";
        }

        /// The level a sheet's texels are read against crosses with the sheet, and falls back with it.
        ///
        /// **The fall-back is the half worth a test.** The shader samples the weather ahead only
        /// where that weather names a sheet, and reads the near one twice where it does not — so a
        /// mean carried half way toward a weather that draws nothing would read every texel of the
        /// near sheet against a level no sheet has, and lift or drop the whole deck by it.
        TEST(RtxSkyBuilderTest, theLevelASheetIsReadAgainstCrossesWithTheSheet)
        {
            SkyContent textures;
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_sky_clear.dds", .mTexture = TextureIndex(3) });
            textures.mSheets.push_back(CloudSheet{ .mName = "tx_sky_rainy.dds", .mTexture = TextureIndex(5) });
            textures.mShell = sShell;
            textures.mSheets[sClear].mMean = 0.4f;
            textures.mSheets[sRain].mMean = 0.2f;

            const osg::Vec3f north(0.0f, 1.0f, 0.0f);
            const auto deck = [&](std::uint32_t next, float blend) {
                return describeClouds(Rtx::CloudCrossing{ .mSheet = sClear,
                                          .mNext = next,
                                          .mBlend = blend,
                                          .mDirection = north,
                                          .mNextDirection = north,
                                          .mScroll = 0.0f },
                    sLight, textures);
            };

            EXPECT_EQ(deck(sRain, 0.0f).mMean, 0.4f);
            EXPECT_EQ(deck(sRain, 1.0f).mMean, 0.2f);

            // A quarter of the way across: `0.75 * 0.4 + 0.25 * 0.2`.
            EXPECT_NEAR(deck(sRain, 0.25f).mMean, 0.35f, 1.0e-6f);

            // Ash names no sheet in the shipped fallbacks, so the shader reads the clear one at both
            // ends of that crossing and this stays the clear one's whatever the blend says.
            EXPECT_EQ(deck(Rtx::sNoSheet, 0.5f).mMean, 0.4f);
        }

        /// **The four cases the rasterizer's two cloud meshes make**: the sheet over the eye at
        /// `1 - blend` and the one arriving at `blend`. Both cross; the near one alone stands whole;
        /// the one ahead alone fades in by the blend, as a crossing out of ash into clear does; and
        /// neither is no deck. A quarter of the way across, with means of 0.4 and 0.2.
        TEST(RtxSkyBuilderTest, aDeckOutOfNoneFadesInAsTheArrivingSheetDoes)
        {
            SkyContent textures;
            textures.mSheets.push_back(
                CloudSheet{ .mName = "tx_sky_clear.dds", .mTexture = TextureIndex(3), .mMean = 0.4f });
            textures.mSheets.push_back(
                CloudSheet{ .mName = "tx_sky_rainy.dds", .mTexture = TextureIndex(5), .mMean = 0.2f });
            textures.mShell = sShell;

            const osg::Vec3f north(0.0f, 1.0f, 0.0f);
            const auto deck = [&](std::uint32_t near, std::uint32_t ahead) {
                return describeClouds(Rtx::CloudCrossing{ .mSheet = near,
                                          .mNext = ahead,
                                          .mBlend = 0.25f,
                                          .mDirection = north,
                                          .mNextDirection = north,
                                          .mScroll = 0.0f },
                    sLight, textures);
            };

            struct Case
            {
                std::uint32_t mNear;
                std::uint32_t mAhead;
                float mOpacity;
                std::uint32_t mTexture;
                std::uint32_t mNext;
                float mMean;
            };
            constexpr std::uint32_t none = Shaders::NO_TEXTURE;
            const std::array<Case, 4> cases{ {
                { sClear, sRain, 1.0f, 3, 5, 0.75f * 0.4f + 0.25f * 0.2f },
                { sClear, Rtx::sNoSheet, 1.0f, 3, 3, 0.4f },
                { Rtx::sNoSheet, sRain, 0.25f, 5, 5, 0.2f },
                { Rtx::sNoSheet, Rtx::sNoSheet, 0.0f, none, none, 0.0f },
            } };
            for (const Case& expected : cases)
            {
                const Shaders::CloudDeck made = deck(expected.mNear, expected.mAhead);
                EXPECT_EQ(made.mOpacity, expected.mOpacity) << expected.mNear << " to " << expected.mAhead;
                EXPECT_EQ(made.mTexture, expected.mTexture) << expected.mNear << " to " << expected.mAhead;
                EXPECT_EQ(made.mNext, expected.mNext) << expected.mNear << " to " << expected.mAhead;
                EXPECT_FLOAT_EQ(made.mMean, expected.mMean) << expected.mNear << " to " << expected.mAhead;
            }
        }

        /// The stars go out when the weather keeps them in, and the sheet is not even named then.
        TEST(RtxSkyBuilderTest, aWeatherThatHidesTheSunHidesTheStarsWithIt)
        {
            SkyContent textures;
            textures.mNight.mField = TextureIndex(8);
            textures.mNight.mTile = 0.9f;
            textures.mNight.mHorizon = 0.4f;

            // Full night, clear weather: all of the sheet.
            EXPECT_EQ(describeStars(1.0f, 1.0f, 0.0f, textures).mFade, 1.0f);
            EXPECT_EQ(describeStars(1.0f, 1.0f, 0.0f, textures).mTexture, 8u);

            // A thunderstorm's `Glare_View` is nought, and under one there are no stars at all.
            EXPECT_EQ(describeStars(1.0f, 0.0f, 0.0f, textures).mFade, 0.0f);
            EXPECT_EQ(describeStars(1.0f, 0.0f, 0.0f, textures).mTexture, Rtx::Shaders::NO_TEXTURE)
                << "and a sheet nobody can see is one nothing has to sample";

            // Nor by day, whatever the weather is doing.
            EXPECT_EQ(describeStars(0.0f, 1.0f, 0.0f, textures).mFade, 0.0f);

            // Half out is half out, and the roll is carried whatever the fade came to.
            EXPECT_EQ(describeStars(0.5f, 1.0f, 2.5f, textures).mFade, 0.5f);
            EXPECT_EQ(describeStars(0.5f, 1.0f, 2.5f, textures).mTurn, 2.5f);

            // **The scale and the fade come off the mesh and are passed through**, which is the
            // whole reason they are fields and not constants: a replaced night sky changes them.
            EXPECT_EQ(describeStars(1.0f, 1.0f, 0.0f, textures).mTile, 0.9f);
            EXPECT_EQ(describeStars(1.0f, 1.0f, 0.0f, textures).mHorizon, 0.4f);

            // And a mesh that gave up no scale draws nothing, rather than dividing by it.
            SkyContent unread;
            unread.mNight.mField = TextureIndex(8);
            EXPECT_EQ(describeStars(1.0f, 1.0f, 0.0f, unread).mTexture, Rtx::Shaders::NO_TEXTURE);
        }

        /// **What the sky holds on a scene, it gives back whole.** The moons' portraits, each
        /// weather's deck and the night sky's field and patches are held by nothing but the sky —
        /// a ray that reached nothing draws them — so a world detached has to drop every one, or
        /// the scene it leaves is never empty and the gate on it can never be asked. One list of
        /// holds is what makes every one of them given back: `SkyReader` keeps it.
        TEST(RtxSkyBuilderTest, whatTheSkyHoldsIsGivenBackWhole)
        {
            SceneIdentities identities;
            SceneDesc scene(identities);
            VFS::Manager vfs;
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Testing::HeldImages images(&vfs, budget);
            for (const Moon moon : { Moon::Masser, Moon::Secunda })
            {
                const osg::ref_ptr<osg::Image> portrait = Testing::makeImage("", 2, 2);
                std::fill_n(portrait->data(), 16, std::uint8_t{ 255 });
                portrait->setFileName(std::string(moonFaceOf(moon).value()));
                images.hold(moonFaceOf(moon), portrait);
            }

            std::vector<ReadingHold> moonHolds;
            ThreadContent thread;
            const Rtx::MoonFaces moons
                = Rtx::addMoonFaces(scene, images, Rtx::MoonSizes{ 94.0f, 40.0f }, thread, moonHolds);
            EXPECT_EQ(scene.textures().getHolds(moons.of(Rtx::Moon::Masser).mSlot), 1u);
            EXPECT_EQ(scene.textures().getHolds(moons.of(Rtx::Moon::Secunda).mSlot), 1u);

            // The content as `addSkyContent` would leave it, built by hand: two decks and a night
            // sky of a field and one patch, held once each, and the rest unset.
            SkyContent content;
            std::vector<ReadingHold> skyHolds;
            for (const std::string_view name : { "tx_sky_clear.dds", "tx_sky_cloudy.dds" })
            {
                const TextureIndex deck = scene.textures().add(VFS::Path::NormalizedView("textures/deck.dds"));
                content.mSheets.push_back(CloudSheet{ .mName = std::string(name), .mTexture = deck });
                skyHolds.push_back(scene.holdReading(deck));
            }
            content.mNight.mField = scene.textures().add(VFS::Path::NormalizedView("textures/stars.dds"));
            skyHolds.push_back(scene.holdReading(content.mNight.mField));
            content.mNight.mPatches[0].mTexture
                = scene.textures().add(VFS::Path::NormalizedView("textures/nebula.dds"));
            skyHolds.push_back(scene.holdReading(content.mNight.mPatches[0].mTexture));

            EXPECT_EQ(scene.textures().getLiveCount(), 5u);
            EXPECT_EQ(scene.textures().getHolds(content.mSheets[sClear].mTexture), 2u)
                << "one file under one wrap is one slot, held once per deck naming it";
            EXPECT_TRUE(scene.isConsistent());

            scene.drop(skyHolds);
            EXPECT_TRUE(skyHolds.empty());
            EXPECT_EQ(scene.textures().getLiveCount(), 2u) << "the moons stand until they are dropped";
            EXPECT_TRUE(scene.isConsistent());

            scene.drop(moonHolds);
            EXPECT_TRUE(scene.isEmpty()) << "a sky given back left a slot standing";

            // A list with nothing in it holds nothing, and dropping it is nothing.
            scene.drop(skyHolds);
            EXPECT_TRUE(scene.isEmpty());
        }

        /// **A deck's sheet this cannot upload is left out, and not drawn as the stand-in**, which
        /// is an opaque grey and over a deck the whole sky. The sources name Clear's and Overcast's;
        /// the archive holds Clear's in RGB 3-3-2, which no upload takes, and not Overcast's.
        ///
        /// **An alpha-only sheet is taken**, as GL samples it: black at its alpha, widened on the way
        /// in. The same archive with Clear's as `A8` gives the deck a slot, and one refusal fewer.
        TEST(RtxSkyBuilderTest, aDeckSheetThisCannotUploadIsLeftOutRatherThanDrawnGrey)
        {
            SceneIdentities identities;
            const std::unique_ptr<VFS::Manager> vfs
                = TestingOpenMW::createTestVFS({ { VFS::Path::NormalizedView("textures/tx_sky_clear.dds"), nullptr } });
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Testing::HeldImages images(vfs.get(), budget);
            Resource::NifFileManager nifs(vfs.get(), budget, nullptr);
            Resource::BgsmFileManager materials(vfs.get(), 0);
            Resource::SptFileManager trees(vfs.get(), 0);
            Resource::SceneManager scenes(vfs.get(), &images, &nifs, &materials, &trees, budget);

            osg::ref_ptr<osg::Image> rgb
                = Testing::makeImage("textures/tx_sky_clear.dds", 4, 4, GL_RGB, GL_UNSIGNED_BYTE_3_3_2);
            images.hold(VFS::Path::NormalizedView("textures/tx_sky_clear.dds"), rgb);

            SceneDesc scene(identities);
            ThreadContent thread;
            std::vector<ReadingHold> holds;
            const SkyContent content = addSkyContent(scene, scenes, sources(), thread, holds);

            ASSERT_EQ(content.mSheets.size(), 2u) << "both names held, so neither is asked again";
            EXPECT_EQ(content.drawable(0), nullptr) << "a grey sky";
            EXPECT_EQ(content.drawable(1), nullptr);
            EXPECT_EQ(
                Testing::findFile(scene.textures(), VFS::Path::NormalizedView("textures/tx_sky_clear.dds")), sNoRow)
                << "a slot the upload would stand in for";
            EXPECT_EQ(scene.refusals().count(Refused::SkyLayer), 5u)
                << "both decks, the cloud cap, the atmosphere and the star dome";

            scene.drop(holds);
            EXPECT_TRUE(scene.isEmpty());

            osg::ref_ptr<osg::Image> alpha
                = Testing::makeImage("textures/tx_sky_clear.dds", 4, 4, GL_ALPHA, GL_UNSIGNED_BYTE);
            images.hold(VFS::Path::NormalizedView("textures/tx_sky_clear.dds"), alpha);

            SceneDesc taken(identities);
            std::vector<ReadingHold> takenHolds;
            const SkyContent takenContent = addSkyContent(taken, scenes, sources(), thread, takenHolds);
            EXPECT_NE(
                Testing::findFile(taken.textures(), VFS::Path::NormalizedView("textures/tx_sky_clear.dds")), sNoRow)
                << "an alpha-only deck left out";
            EXPECT_EQ(taken.refusals().count(Refused::SkyLayer), 4u)
                << "Overcast's, the cap, the atmosphere, the stars";
            taken.drop(takenHolds);
        }

        /// **A sheet a script names is opened once and drawn**, with its mean read off it, as the
        /// rasterizer loads a deck when the name changes. A 4 × 4 sheet, white at an alpha of 102: a
        /// mean luminance of one over the alpha. Opened as the game opens it, a header holding no texels.
        TEST(RtxSkyBuilderTest, aSheetAScriptNamesIsOpenedOnceAndDrawn)
        {
            SceneIdentities identities;
            const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS(
                { { VFS::Path::NormalizedView("textures/tx_script_sky.dds"), nullptr } });
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Testing::HeldImages images(vfs.get(), budget);
            Resource::NifFileManager nifs(vfs.get(), budget, nullptr);
            Resource::BgsmFileManager materials(vfs.get(), 0);
            Resource::SptFileManager trees(vfs.get(), 0);
            const Testing::DerivedHeaders derived(images);
            Resource::SceneManager scenes(vfs.get(), &images, &nifs, &materials, &trees, budget);

            osg::ref_ptr<osg::Image> sheet = Testing::makeImage("textures/tx_script_sky.dds", 4, 4);
            for (std::size_t texel = 0; texel < 16; ++texel)
            {
                std::fill_n(sheet->data() + texel * 4, 3, std::uint8_t{ 255 });
                sheet->data()[texel * 4 + 3] = 102;
            }
            images.hold(VFS::Path::NormalizedView("textures/tx_script_sky.dds"), sheet);

            SceneDesc scene(identities);
            ThreadContent thread;
            std::vector<ReadingHold> holds;
            SkyContent content;
            const std::uint32_t at = addCloudSheet(scene, scenes, thread, holds, "tx_script_sky.dds", content);

            EXPECT_EQ(content.sheetNamed("tx_script_sky.dds"), at);
            const CloudSheet* const opened = content.drawable(at);
            ASSERT_NE(opened, nullptr);
            EXPECT_NE(
                Testing::findFile(scene.textures(), VFS::Path::NormalizedView("textures/tx_script_sky.dds")), sNoRow);
            EXPECT_NEAR(opened->mMean, 1.0f, 1e-5f);

            scene.drop(holds);
            EXPECT_TRUE(scene.isEmpty());
        }

        /// A scene manager a test can put a loaded mesh into, for the reason `HeldImages` gives.
        class HeldScenes : public Resource::SceneManager
        {
        public:
            using Resource::SceneManager::SceneManager;

            void hold(VFS::Path::NormalizedView path, osg::ref_ptr<osg::Node> node)
            {
                // In place of what the key held, as a load of a key let go of would.
                mCache->removeFromObjectCache(path.value());
                mCache->getOrLoad(path.value(),
                    [&] { return Resource::Loaded<osg::ref_ptr<osg::Node>>{ .mValue = std::move(node) }; });
            }
        };

        /// A patch of the dome ten degrees across, straight up, painted with `image`.
        osg::ref_ptr<osg::Geometry> patchOf(const osg::ref_ptr<osg::Image>& image)
        {
            const float edge = std::sin(osg::DegreesToRadians(5.0f));
            osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
            for (const osg::Vec3f& corner : { osg::Vec3f(-edge, -edge, 1.0f), osg::Vec3f(edge, -edge, 1.0f),
                     osg::Vec3f(edge, edge, 1.0f), osg::Vec3f(-edge, edge, 1.0f) })
                vertices->push_back(corner);
            osg::ref_ptr<osg::Vec2Array> coords = new osg::Vec2Array;
            for (const osg::Vec2f& coord :
                { osg::Vec2f(0.0f, 0.0f), osg::Vec2f(1.0f, 0.0f), osg::Vec2f(1.0f, 1.0f), osg::Vec2f(0.0f, 1.0f) })
                coords->push_back(coord);

            osg::ref_ptr<osg::Geometry> patch = new osg::Geometry;
            patch->setVertexArray(vertices);
            patch->setTexCoordArray(0, coords);
            patch->getOrCreateStateSet()->setTextureAttribute(0, new osg::Texture2D(image));
            return patch;
        }

        /// **A star sheet this cannot upload is refused by name and left out**, as a deck's is:
        /// taken, it would stand in as an opaque grey. The dome holds two patches, an alpha alone
        /// first, which no upload takes, and four channels after it, which takes the first patch.
        TEST(RtxSkyBuilderTest, aStarSheetThisCannotUploadIsRefusedByNameAndLeftOut)
        {
            SceneIdentities identities;
            constexpr VFS::Path::NormalizedView dome("meshes/sky_night_02.nif");
            const std::unique_ptr<VFS::Manager> vfs = TestingOpenMW::createTestVFS({ { dome, nullptr } });
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Resource::ImageManager images(vfs.get(), budget);
            Resource::NifFileManager nifs(vfs.get(), budget, nullptr);
            Resource::BgsmFileManager materials(vfs.get(), 0);
            Resource::SptFileManager trees(vfs.get(), 0);
            HeldScenes scenes(vfs.get(), &images, &nifs, &materials, &trees, budget);

            osg::ref_ptr<osg::Image> rgb
                = Testing::makeImage("textures/star_rgb.dds", 4, 4, GL_RGB, GL_UNSIGNED_BYTE_3_3_2);
            osg::ref_ptr<osg::Image> rgba = Testing::makeImage("textures/star_rgba.dds", 4, 4);

            osg::ref_ptr<osg::Group> night = new osg::Group;
            night->addChild(patchOf(rgb));
            night->addChild(patchOf(rgba));
            scenes.hold(dome, night);

            SceneDesc scene(identities);
            ThreadContent thread;
            std::vector<ReadingHold> holds;
            const Result<NightSky, std::string> sky = readNightSky(
                scene, scenes, dome, VFS::Path::NormalizedView("meshes/sky_night_01.nif"), thread, holds);
            ASSERT_TRUE(sky.isOk()) << sky.error();

            EXPECT_EQ(scene.refusals().count(Refused::SkyLayer), 1u);
            EXPECT_EQ(Testing::findFile(scene.textures(), VFS::Path::NormalizedView("textures/star_rgb.dds")), sNoRow)
                << "a slot the upload would stand in for";
            EXPECT_EQ(sky.value().mPatches[0].mTexture,
                Testing::findFile(scene.textures(), VFS::Path::NormalizedView("textures/star_rgba.dds")));
            EXPECT_NE(sky.value().mPatches[0].mTexture, sNoRow);
            EXPECT_EQ(sky.value().mPatches[1].mTexture, sNoRow) << "the refused sheet took a patch";

            EXPECT_EQ(holds.size(), 1u) << "a hold on the one sheet it took";
            scene.drop(holds);
            EXPECT_TRUE(scene.isEmpty());
        }

        /// A star dome the archives hold neither spelling of is a gap in the content, named rather
        /// than read as a night with no stars in it. The message names the file that was tried last.
        ///
        /// **Refused, and then the sky goes on without it.** Content short of a file is content the
        /// game still runs, so what reads the whole sky refuses each file to the scene by name —
        /// both meshes, and the decks' sheets — and hangs no layer, no deck and no stars, holding
        /// nothing for them.
        TEST(RtxSkyBuilderTest, aSkyMeshTheArchivesDoNotHoldIsNamedAndTheSkyGoesOnWithoutIt)
        {
            SceneIdentities identities;
            VFS::Manager vfs;
            Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
            Resource::ImageManager images(&vfs, budget);
            Resource::NifFileManager nifs(&vfs, budget, nullptr);
            Resource::BgsmFileManager materials(&vfs, 0);
            Resource::SptFileManager trees(&vfs, 0);
            Resource::SceneManager scenes(&vfs, &images, &nifs, &materials, &trees, budget);
            SceneDesc scene(identities);
            ThreadContent thread;
            std::vector<ReadingHold> holds;

            const Result<NightSky, std::string> night
                = readNightSky(scene, scenes, VFS::Path::NormalizedView("meshes/sky_night_02.nif"),
                    VFS::Path::NormalizedView("meshes/sky_night_01.nif"), thread, holds);
            ASSERT_FALSE(night.isOk()) << "a missing star dome was read as no stars";
            EXPECT_EQ(night.error(), "the archives hold neither it nor \"meshes/sky_night_01.nif\"");

            const SkyContent content = addSkyContent(scene, scenes, sources(), thread, holds);

            EXPECT_EQ(scene.refusals().count(Refused::SkyLayer), 5u)
                << "the cloud cap, the atmosphere, the star dome, and the Clear and Overcast decks the sources name";
            EXPECT_EQ(content.mAtmosphere.mZenithShare, 0.0f) << "no atmosphere: the fog colour everywhere";
            EXPECT_EQ(content.mShell.mTiles, osg::Vec2f()) << "no layer to hang a deck on";
            EXPECT_EQ(content.mNight.mField, sNoRow) << "and no stars";
            for (const NightSky::Patch& patch : content.mNight.mPatches)
                EXPECT_EQ(patch.mTexture, sNoRow);
            EXPECT_TRUE(holds.empty()) << "a hold taken for a sky that is not there";
            EXPECT_TRUE(scene.isEmpty());
        }
    }
}
