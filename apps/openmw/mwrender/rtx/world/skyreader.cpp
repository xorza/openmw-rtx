#include "skyreader.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <limits>
#include <optional>

#include <glm/ext/vector_float4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include <apps/openmw/mwrender/sceneframe.hpp>
#include <apps/openmw/mwrender/sky.hpp>
#include <apps/openmw/mwrender/skystate.hpp>
#include <apps/openmw/mwrender/skyutil.hpp>
#include <components/common/math/math.hpp>
#include <components/convert/convert.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/fallback/fallback.hpp>
#include <components/measures/constants.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/environment/moonfaces.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/world/fogbuilder.hpp>
#include <components/rtx/world/skylight.hpp>
#include <components/rtx/world/sunglare.hpp>
#include <components/settings/values.hpp>
#include <components/sky/moonstate.hpp>
#include <components/sky/skyclock.hpp>
#include <components/sky/weather.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender {
namespace {
Rtx::RoomReading readRoom(const ESM::Cell::AMBIstruct& record) {
    return Rtx::RoomReading{
        .mAmbient = record.mAmbient,
        .mSunlight = record.mSunlight,
        .mFog = record.mFog,
        .mFogDensity = record.mFogDensity,
    };
}

glm::vec3 waterScatter() {
    // The content's water colour at its weight, and not the air's share `FogManager` mixes in: read
    // as the water's albedo that share would turn a clear noon's sea a muddy grey and undo the
    // pairing `look.h` states with `WATER_EXTINCTION`.
    const glm::vec4 colour = Fallback::Map::getColour("Water_UnderwaterColor");
    return glm::vec3(colour.r, colour.g, colour.b) * Fallback::Map::getFloat("Water_UnderwaterColorWeight");
}
} // namespace

SkyReader::SkyReader()
    : mMoonPaint(Rtx::decodeColour(Fallback::Map::getColour("Moons_Script_Color")))
    , mGlare(Sky::SunGlareFader::read())
    , mMoonSizes{ Fallback::Map::getFloat("Moons_Masser_Size"), Fallback::Map::getFloat("Moons_Secunda_Size") }
    , mWaterScatter(waterScatter()) {}

Rtx::SkySources SkyReader::sources() {
    Rtx::SkySources sources{
        .mClouds = Settings::models().mSkyclouds,
        .mAtmosphere = Settings::models().mSkyatmosphere,
        .mStars = Settings::models().mSkynight02,
        .mStarsFallback = Settings::models().mSkynight01,
        .mCloudSheets = {},
    };
    for (std::size_t weather = 0; weather < Sky::sWeatherCount; ++weather) {
        sources.mCloudSheets[weather] = Fallback::Map::getString(
            std::format("Weather_{}_Cloud_Texture", Sky::nameOf(static_cast<Sky::Weather>(weather)))
        );
    }
    return sources;
}

void SkyReader::listAssets(
    const VFS::Manager& vfs,
    std::vector<VFS::Path::Normalized>& models,
    std::vector<VFS::Path::Normalized>& textures
) {
    const Rtx::SkySources sky = sources();
    models.push_back(sky.mClouds);
    models.push_back(sky.mAtmosphere);
    if (vfs.exists(sky.mStars)) {
        models.push_back(sky.mStars);
    }
    models.push_back(sky.mStarsFallback);

    for (const Sky::Moon moon : { Sky::Moon::Masser, Sky::Moon::Secunda }) {
        textures.emplace_back(Rtx::moonFaceOf(moon));
    }
}

void SkyReader::attach(Rtx::SceneDesc& scene, Resource::SceneManager& scenes, Rtx::ThreadContent& thread) {
    mMoonFaces = Rtx::addMoonFaces(scene, *scenes.getImageManager(), mMoonSizes, thread, mHolds);
    mSkyContent = Rtx::addSkyContent(scene, scenes, sources(), thread, mHolds);
    mTimescaleClouds = Fallback::Map::getBool("Weather_Timescale_Clouds");
}

void SkyReader::follow(
    const SkyState& sky,
    Rtx::SceneDesc& scene,
    Resource::SceneManager& scenes,
    Rtx::ThreadContent& thread
) {
    for (const VFS::Path::NormalizedView name : { sky.mWeather.mCloudTexture, sky.mWeather.mNextCloudTexture }) {
        if (!name.empty() && mSkyContent.sheetNamed(name.value()) == Rtx::sNoSheet) {
            Rtx::addCloudSheet(scene, scenes, thread, mHolds, name.value(), mSkyContent);
        }
    }
}

void SkyReader::detach(Rtx::SceneDesc& scene) {
    scene.drop(mHolds);
    mSkyContent = Rtx::SkyContent{};
    mMoonFaces = Rtx::MoonFaces{};
}

Rtx::WorldReading SkyReader::read(
    const SkyState& sky,
    const WorldState& world,
    const Precipitation& falling,
    const double seconds,
    const float reach
) const {
    const WeatherResult& weather = sky.mWeather;

    // Where the sun is drawn, and the light comes back along it. Not the light's own position,
    // which `match sunlight to sun` may have left on the orbit; nothing that traces can hold both.
    const glm::vec4 disc = Convert::toGlm(sunDiscOf(sky, world));
    glm::vec3 discAt(disc.x, disc.y, disc.z);
    if (Common::length2(discAt) > 0.0f) {
        Common::normalizeInPlace(discAt);
    }

    // A room's light out of the record the cell wrote and not the rasterizer's reading of it,
    // which lifts the ambient for its own falloff and points a directional light.
    const std::optional<Rtx::Daylight> room
        = world.mRoom.has_value() ? std::optional(Rtx::makeRoomLight(readRoom(*world.mRoom))) : std::nullopt;

    // The horizon is the fog and the zenith is the sky's own, which is the pair Morrowind
    // records. Decoded here, because the world does not know what a transport is.
    const glm::vec3 haze = room.has_value() ? room->mSkyHorizon : Rtx::decodeColour(Convert::toGlm(world.mAir.mColour));

    // Whether there is a sky to draw, as the game decides it (`WorldState::mSkyShown`). Off, the
    // rasterizer hides the sky node whole and clears to the fog colour, while the sun and weather go
    // on lighting.
    const bool skyShown = world.mSkyShown;

    // An interior has no sky colour, as the weather system stops writing it indoors, so the air's own
    // stands in. A sky turned off keeps it: what the sky lights is unchanged, and what an eye sees there
    // is the frame's to say (`Rtx::WorldReading::mSkyDrawn`).
    const glm::vec3 zenith = room.has_value() ? room->mSkyZenith : Rtx::decodeColour(Convert::toGlm(weather.mSkyColor));

    // The sun is not assembled here: everything the world says about it goes to the one builder
    // that decides what a sun may be, and the light is taken whole from whichever built it.
    const Rtx::SkyReading reading{
        .mSunPosition = discAt,

        // Off the hour rather than off the disc's alpha, which the rasterizer leaves at one all
        // night with the disc hidden.
        .mSunShare = Rtx::sunShareAt(world.mGameHour, sky.mTimes),
        .mSunShareAloft = Rtx::sunShareAloft(world.mGameHour, sky.mTimes),
        .mSunColour = Rtx::decodeColour(Convert::toGlm(world.mSunColour)),
        .mAmbient = Rtx::decodeColour(Convert::toGlm(world.mAmbientBeforeNightEye)),
        .mDiscColour = Rtx::decodeColour(Convert::toGlm(weather.mSunDiscColor)),
        .mGlare = weather.mGlareView,
    };
    const Rtx::Skylight light = room.has_value() ? room->mLight : Rtx::makeSkylight(reading);

    // The record and not the ramp `FogManager` made of it, which exists to hide a far clip plane: its
    // depth, and the distant fog's factor and offset, the offset a percentage as `WeatherManager` hands
    // it on. A quasi-exterior stands in the weather's air, as handed to `roomFog` it closed over the
    // sky. The base wind and not the gust: the fog's depth and drift are the weather's settled character.
    const Rtx::WeatherAir open{
        .mColour = haze,
        .mDepth = weather.mFogDepth,
        .mDistantFactor = weather.mDLFogFactor,
        .mDistantOffset = weather.mDLFogOffset / 100.0f,
        .mWind = weather.mBaseWindSpeed,
    };
    const auto openAir = world.mLocation == Location::Exterior ? &Rtx::exteriorFog : &Rtx::quasiExteriorFog;
    const Rtx::Fog air = room.has_value() ? room->mFog : openAir(open, reach);

    // Before the frame rather than into it, because the deck is lit by them (`Rtx::deckLight`).
    std::array<Rtx::MoonPlacement, 2> moons{};
    for (std::size_t moon = 0; moon < moons.size(); ++moon) {
        const Sky::MoonState& state = sky.mMoons[moon];

        // The glare is applied here, where the rasterizer applies it too
        // (`SkyManager::setWeather` calls `Moon::adjustTransparency` after the hand-over).
        moons[moon] = Rtx::placeMoon(
            mMoonFaces, static_cast<Sky::Moon>(moon), state.mRotationFromHorizon, state.mRotationFromNorth,
            state.mPhaseEighths, state.mDaylightFade * weather.mGlareView
        );
    }

    // Secunda alone, as `SkyManager::setMoonColour` paints it.
    if (world.mMoonRed) {
        moons[static_cast<std::size_t>(Sky::Moon::Secunda)].mPaint = mMoonPaint;
    }

    // Nothing recorded is not a rate: `MWWorld::Weather::cloudBlendFactor` divides by
    // `Clouds_Maximum_Percent`. The fallbacks' nought for ash and blight no longer reaches it
    // (`esmfallbacks.lua` leaves the record's default standing), but a share past one, an infinity or a
    // NaN would still mix the tracer's whole sky. Nothing recorded means the deck has crossed at once.
    const float cloudBlend
        = std::isfinite(weather.mCloudBlendFactor) ? std::clamp(weather.mCloudBlendFactor, 0.f, 1.f) : 1.f;

    return Rtx::WorldReading{
            .mDaylight = Rtx::Daylight{
                .mLight = light,
                .mSkyHorizon = haze,
                .mSkyZenith = zenith,

                // The engine's four-point `Stars` ramp at this hour, before the weather's glare is
                // taken off it, and nothing by day.
                .mStarFade = weather.mNight ? weather.mNightFade : 0.f,
                .mCloudGlow = Rtx::nightCloudGlow(Convert::toGlm(weather.mFogColor), reading.mSunShareAloft),
                .mFog = air,
            },
            .mOutdoors = world.isOutdoors(),
            .mSkyDrawn = skyShown,
            .mGlare = weather.mGlareView,
            .mStarRoll = Sky::starRoll(world.mGameTime),
            .mMoons = moons,
            .mClouds = Rtx::CloudCrossing{
                // The sheets the weather names, as the rasterizer is handed them. The one ahead
                // only while a weather is arriving: outside a transition the engine leaves the last
                // one's name standing at a blend of nothing.
                .mSheet = mSkyContent.sheetNamed(weather.mCloudTexture.value()),
                .mNext = world.mNextWeatherId.has_value() ? mSkyContent.sheetNamed(weather.mNextCloudTexture.value())
                                                          : Rtx::sNoSheet,
                .mBlend = cloudBlend,
                // Reported rather than derived, because an ash or blight storm blows off Red
                // Mountain at the player; one each, because the rasterizer turns each of its two
                // cloud meshes by its own weather's storm.
                .mDirection = Convert::toGlm(weather.mStormDirection),
                .mNextDirection = Convert::toGlm(weather.mNextStormDirection),
                .mScroll = mClock.mCloudScroll,
            },

            // Negative infinity and not zero: zero is sea level, and a cell with no water has to
            // answer "how deep is this point" with never.
            .mWaterLevel = world.mWater.isShown() ? world.mWater.mHeight : -std::numeric_limits<float>::infinity(),

            .mWaterScatter = mWaterScatter,

            // What the sea is animated by, in elapsed seconds rather than frames, or the sea would
            // slow down whenever the frame did.
            .mSeconds = seconds,
            .mSkySeconds = mClock.mSeconds,

            .mRainOnWater = falling.getRainOnWater(),

            // The top of the box the rasterizer's `PrecipitationOccluder::update` draws its depth
            // map from: the precipitation's own range and a cell over it, above the eye. Nought
            // where `weather particle occlusion` is off, or where the game says what is falling is
            // not the kind a roof stops — ash and blight blow under one, and rain and snow do not.
            .mShelterHeight
            = falling.isOccluded() ? falling.getOcclusionRange().z() + Constants::CellSizeInUnits : 0.0f,

            // The fader's strength as `SunGlareCallback` multiplies it up: `_Max` by the time-of-day fade by
            // the weather's `Glare_View` by the disc's sunrise and sunset alpha. The glare hangs under the
            // sun's transform, so a hidden sun or a sky `tsky` turned off draws none.
            .mSunGlare = Rtx::SunGlare{
                .mFader = mGlare,
                .mFade = skyShown && sky.mSunUp ? sky.mGlareFade * weather.mGlareView * weather.mSunDiscColor.a() : 0.0f,
            },

            // **Out of the world's light, both indoors and out**: the room's fill and the sky's
            // ambient are read without it, and the display chain lays it over the picture.
            .mNightEye = glm::vec3(world.mNightEye.x(), world.mNightEye.y(), world.mNightEye.z()),
        };
}
} // namespace MWRender
