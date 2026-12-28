#include "place.hpp"

#include <cassert>
#include <cmath>
#include <cstdint>
#include <format>
#include <string_view>

#include <apps/rtxtool/instruments/numberof.hpp>
#include <components/misc/worldposition.hpp>

#include "blockfile.hpp"

namespace RtxTool
{
    CellAddress::CellAddress(const std::string_view spelling)
        : mSpelling(spelling)
    {
        const std::size_t comma = spelling.find(',');
        if (comma == std::string_view::npos)
            return;

        const std::optional<std::int32_t> x = numberOf<std::int32_t>(trimmed(spelling.substr(0, comma)));
        const std::optional<std::int32_t> y = numberOf<std::int32_t>(trimmed(spelling.substr(comma + 1)));
        if (x.has_value() && y.has_value())
            *this = exterior(*x, *y);
    }

    CellAddress CellAddress::exterior(const std::int32_t gridX, const std::int32_t gridY)
    {
        CellAddress cell;
        cell.mSpelling = std::format("{},{}", gridX, gridY);
        cell.mExterior = true;
        return cell;
    }

    CellAddress CellAddress::interior(const std::string_view name)
    {
        CellAddress cell;
        cell.mSpelling = name;
        return cell;
    }

    Misc::WorldPosition Stand::getLook() const
    {
        assert(mEye.has_value());

        if (!mLook.has_value() || (*mLook - *mEye).length2() <= 0.0)
            return *mEye + osg::Vec3d(0.0, 1.0, 0.0);

        return *mLook;
    }

    bool Stand::lookAt(const Misc::WorldPosition& look)
    {
        if (!mEye.has_value())
            return false;

        mLook = look;
        return true;
    }

    osg::Vec3f Stand::getRotation() const
    {
        // The difference in doubles and narrowed once: a facing has no place.
        osg::Vec3f forward(getLook() - *mEye);
        forward.normalize();

        // Clamped because a normalised vector's z can land a bit past one, and `asin` answers a NaN
        // rather than a right angle when it does.
        return osg::Vec3f(-std::asin(std::clamp(forward.z(), -1.0f, 1.0f)), 0.0f, std::atan2(forward.x(), forward.y()));
    }

    osg::Vec3f Stand::forwardOf(const osg::Vec3f& rotation)
    {
        const float level = std::cos(rotation.x());
        return osg::Vec3f(std::sin(rotation.z()) * level, std::cos(rotation.z()) * level, -std::sin(rotation.x()));
    }

    osg::Vec3f Stand::getLevelAhead() const
    {
        const float yaw = getRotation().z();
        return osg::Vec3f(std::sin(yaw), std::cos(yaw), 0.0f);
    }

    Approach Stand::approachFrom(
        const float left, const float behind, const float step, const std::uint32_t frames) const
    {
        assert(mEye.has_value() && frames >= 2 && step > 0.0f);

        const osg::Vec3f ahead = getLevelAhead();
        const osg::Vec3f right(ahead.y(), -ahead.x(), 0.0f);
        const Misc::WorldPosition look = getLook();

        // **Arriving at the last frame and not before it**: the route moves the eye at each measured
        // frame, `frames - 1` steps from the first to the last.
        return Approach{
            .mFrom = Stand{ .mCell = mCell,
                .mEye = *mEye - osg::Vec3d(right * left) - osg::Vec3d(ahead * behind),
                .mLook = look,
                .mLamps = mLamps,
                .mArms = mArms },
            .mRoute = Route{ .mTo = *mEye,
                .mLookTo = look,
                .mSpeed = std::hypot(left, behind) / (step * static_cast<float>(frames - 1)),
                .mWorldHeld = true },
        };
    }

    bool readPlace(const BlockFile& file, const BlockField& field, Place& place)
    {
        if (field.mName == "cell")
            place.mStand.mCell = CellAddress(field.mValue);
        else if (field.mName == "pos")
            place.mStand.mEye = file.point(field);
        else if (field.mName == "look")
            place.mStand.mLook = file.point(field);
        else if (field.mName == "note")
            place.mNote = field.mValue;
        else if (field.mName == "hour")
            place.mSky.mHour = file.hour(field);
        else if (field.mName == "weather")
            place.mSky.mWeather = file.weather(field);
        else if (field.mName == "air")
            place.mSky.mAir = file.air(field);
        else if (field.mName == "lamps")
            place.mStand.mLamps = file.boolean(field);
        else if (field.mName == "arms")
            place.mStand.mArms = file.weaponId(field);
        else
            return false;

        return true;
    }

    Place unstood(Place place)
    {
        place.mStand.mEye.reset();
        place.mStand.mLook.reset();
        place.mSky = PlaceSky{};
        return place;
    }
}
