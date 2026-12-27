#include "stopdescription.hpp"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>

#include <osg/Math>

#include <components/misc/worldposition.hpp>
#include <components/rtx/frame/renderprofile.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/world/weather.hpp>

#include "hourdescription.hpp"

namespace RtxTool
{
    namespace
    {
        /// A view id derived from a cell's name, for a window that was opened without one.
        ///
        /// Something to paste rather than something to keep: the ids in the file are chosen to say
        /// what a view is *for*, which a cell name cannot.
        std::string slugOf(std::string_view cell)
        {
            std::string slug;
            for (const char letter : cell)
            {
                const bool plain = (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z')
                    || (letter >= '0' && letter <= '9');
                if (plain)
                    slug += static_cast<char>(std::tolower(static_cast<std::uint8_t>(letter)));
                else if (!slug.empty() && slug.back() != '-')
                    slug += '-';
            }

            while (!slug.empty() && slug.back() == '-')
                slug.pop_back();

            return slug.empty() ? "new-view" : slug;
        }
    }

    float bearingOf(const Stand& stand)
    {
        const float degrees = osg::RadiansToDegrees(stand.getRotation().z());
        return degrees < 0.0f ? degrees + 360.0f : degrees;
    }

    float climbOf(const Stand& stand)
    {
        return osg::RadiansToDegrees(-stand.getRotation().x());
    }

    std::string describeSpot(const Place& place)
    {
        const Misc::WorldPosition& eye = *place.mStand.mEye;

        return std::format("# {} at {:.0f}, {:.0f}, {:.0f} — bearing {:.0f}°, climb {:.0f}° — day {}, {}, {}\n",
            place.mStand.mCell.getSpelling(), eye.x(), eye.y(), eye.z(), bearingOf(place.mStand), climbOf(place.mStand),
            place.mSky.mDay.value_or(0), describeHour(place.mSky.mHour.value_or(sDefaultHour)),
            Rtx::nameOf(place.mSky.mWeather.value_or(sDefaultWeather)));
    }

    std::string describeAir(const Rtx::AirClock& air)
    {
        return std::format("{},{},{},{}", air.mSky.mSeconds, air.mSky.mCloudScroll, air.mCarried.x(), air.mCarried.y());
    }

    std::string describeId(const Place& place)
    {
        return slugOf(place.mName);
    }

    std::string describeBlock(const Place& place)
    {
        std::string block = std::format("[{}]\n", describeId(place));

        if (!place.mNote.empty())
            block += std::format("note = {}\n", place.mNote);

        const Misc::WorldPosition& eye = *place.mStand.mEye;
        const Misc::WorldPosition look = place.mStand.getLook();
        block += std::format("cell = {}\npos = {}, {}, {}\nlook = {}, {}, {}\n", place.mStand.mCell.getSpelling(),
            eye.x(), eye.y(), eye.z(), look.x(), look.y(), look.z());

        // Each condition only where the window was not at the file's own, because one written down fixes the place
        // under it: a block from a window flown at dawn in a storm has to bring both, and one from clear noon should
        // leave the view free to be measured under whatever a run names.
        if (place.mSky.mHour.has_value() && *place.mSky.mHour != sDefaultHour)
            block += std::format("hour = {}\n", *place.mSky.mHour);

        if (place.mSky.mWeather.has_value() && *place.mSky.mWeather != sDefaultWeather)
            block += std::format("weather = {}\n", Rtx::nameOf(*place.mSky.mWeather));

        if (!place.mStand.mLamps)
            block += "lamps = false\n";

        if (!place.mStand.mArms.empty())
            block += std::format("arms = {}\n", place.mStand.mArms);

        // Always where it is known, since no air is the file's own: one left out is whatever the
        // run's frames carried it to.
        if (place.mSky.mAir.has_value())
            block += std::format("air = {}\n", describeAir(*place.mSky.mAir));

        return block;
    }

    std::string describeCommand(const Place& place)
    {
        const Misc::WorldPosition& eye = *place.mStand.mEye;
        const Misc::WorldPosition look = place.mStand.getLook();

        // Quoted, because an interior's name has spaces and commas in it; `=` on every switch,
        // because a leading minus reads as an option otherwise, as `--pos`'s help says.
        std::string command = std::format(
            "# openmw-rtxtool view --cell=\"{}\" --pos={},{},{} --look={},{},{} --hour={} --day={} --weather={}",
            place.mStand.mCell.getSpelling(), eye.x(), eye.y(), eye.z(), look.x(), look.y(), look.z(),
            place.mSky.mHour.value_or(sDefaultHour), place.mSky.mDay.value_or(0),
            Rtx::nameOf(place.mSky.mWeather.value_or(sDefaultWeather)));

        if (place.mSky.mAir.has_value())
            command += std::format(" --air={}", describeAir(*place.mSky.mAir));

        // What the line has no option for, so a window it opens is known for another picture than the block's.
        if (!place.mStand.mLamps)
            command += " # the block alone says lamps = false";
        if (!place.mStand.mArms.empty())
            command += std::format(" # the block alone says arms = {}", place.mStand.mArms);

        command += '\n';
        return command;
    }

    std::string describeKey(const Place& place)
    {
        return describeBlock(place) + std::format("day = {}\n", place.mSky.mDay.value_or(0));
    }

    std::string describeStanding(const Place& place)
    {
        return describeSpot(place) + describeBlock(place) + describeCommand(place);
    }

    std::string_view describeUpscaler(const Rtx::RenderProfile& profile)
    {
        return Rtx::upscales(profile.mUpscale) ? Rtx::sUpscalerNames.name(profile.mUpscaler) : "no";
    }

    std::string_view writeSkyNote(const std::span<char> room, const SkyNote& note)
    {
        // `describeHour`'s minute, so the title and the block a window prints agree on it.
        const std::int32_t minutes = minuteOfDay(note.mHour);

        // Cut down and never rounded up: a hundred means arrived.
        const auto percent = static_cast<std::int32_t>(note.mCrossed * 100.0f);

        const auto [end, length] = note.mArriving.empty()
            ? std::format_to_n(room.data(), static_cast<std::ptrdiff_t>(room.size()), "{}, {:02}:{:02}", note.mWeather,
                  minutes / 60, minutes % 60)
            : std::format_to_n(room.data(), static_cast<std::ptrdiff_t>(room.size()), "{} → {} {}%, {:02}:{:02}",
                  note.mWeather, note.mArriving, percent, minutes / 60, minutes % 60);

        assert(static_cast<std::size_t>(length) <= room.size() && "the sky note outgrew its room");
        return std::string_view(room.data(), std::min(static_cast<std::size_t>(length), room.size()));
    }
}
