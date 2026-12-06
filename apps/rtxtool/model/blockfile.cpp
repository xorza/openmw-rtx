#include "blockfile.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>

#include <apps/rtxtool/instruments/wholenumber.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/worldposition.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/world/weather.hpp>

#include "place.hpp"

namespace RtxTool
{
    namespace
    {
        /// `text` cut at its commas into exactly `into.size()` pieces, each trimmed, or false where
        /// it has any other number of them.
        bool splitExactly(std::string_view text, std::span<std::string_view> into)
        {
            for (std::size_t at = 0; at < into.size(); ++at)
            {
                const bool last = at + 1 == into.size();
                const std::size_t comma = text.find(',');
                if ((comma == std::string_view::npos) != last)
                    return false;

                into[at] = trimmed(text.substr(0, comma));
                if (!last)
                    text.remove_prefix(comma + 1);
            }

            return true;
        }
    }

    std::optional<Misc::WorldPosition> parsePosition(std::string_view text)
    {
        std::array<std::string_view, 3> pieces;
        if (!splitExactly(text, pieces))
            return std::nullopt;

        std::array<double, 3> along{};
        for (std::size_t axis = 0; axis < pieces.size(); ++axis)
        {
            // **No further than a float reaches**: the game stands a body there in floats, and a number past
            // their last is no place to it.
            const std::optional<double> value = wholeNumber<double>(pieces[axis]);
            if (!value.has_value() || std::abs(*value) > double{ std::numeric_limits<float>::max() })
                return std::nullopt;

            along[axis] = *value;
        }

        return Misc::WorldPosition(along[0], along[1], along[2]);
    }

    std::optional<Rtx::AirClock> parseAir(std::string_view text)
    {
        std::array<std::string_view, 4> pieces;
        if (!splitExactly(text, pieces))
            return std::nullopt;

        const std::optional<double> seconds = wholeNumber<double>(pieces[0]);
        const std::optional<float> scroll = wholeNumber<float>(pieces[1]);
        const std::optional<double> x = wholeNumber<double>(pieces[2]);
        const std::optional<double> y = wholeNumber<double>(pieces[3]);
        if (!seconds.has_value() || !scroll.has_value() || !x.has_value() || !y.has_value())
            return std::nullopt;

        // The ranges the clocks keep: `Sky::SkyClock::step` only adds to the seconds and wraps the
        // scroll at four, and a carry is a sum of finite steps.
        if (!(*seconds >= 0.0) || !(*scroll >= 0.0f) || !(*scroll < 4.0f))
            return std::nullopt;

        return Rtx::AirClock{ .mSky = { .mSeconds = *seconds, .mCloudScroll = *scroll }, .mCarried = { *x, *y } };
    }

    std::string_view trimmed(std::string_view text)
    {
        const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
        while (!text.empty() && blank(text.front()))
            text.remove_prefix(1);
        while (!text.empty() && blank(text.back()))
            text.remove_suffix(1);
        return text;
    }

    std::vector<std::string> splitNames(std::string_view text)
    {
        std::vector<std::string> names;

        for (std::size_t at = 0; at <= text.size();)
        {
            const std::size_t comma = std::min(text.find(',', at), text.size());
            const std::string_view name = trimmed(text.substr(at, comma - at));

            if (!name.empty())
                names.emplace_back(name);

            at = comma + 1;
        }

        return names;
    }

    BlockFile::BlockFile(std::istream& in, std::string source)
        : mSource(std::move(source))
    {
        std::size_t number = 0;
        for (std::string line; std::getline(in, line);)
        {
            ++number;
            const std::string_view text = trimmed(line);
            if (text.empty() || text.front() == '#')
                continue;

            if (text.front() == '[')
            {
                if (text.back() != ']')
                    refuse(number, "a section's name is not closed by ]");

                mBlocks.push_back(
                    Block{ .mName = std::string(trimmed(text.substr(1, text.size() - 2))), .mLine = number });
                continue;
            }

            const std::size_t equals = text.find('=');
            if (equals == std::string_view::npos)
                refuse(number, std::format("\"{}\" is neither a [section], a field = value, nor a # comment", text));
            if (mBlocks.empty())
                refuse(number, "a field comes before the first [section]");

            // One value a field, in every schema: else a second `pos` would win and a second `speed` lose, by
            // whichever reader read it, and a typo would be a quiet choice.
            Block& block = mBlocks.back();
            const std::string_view name = trimmed(text.substr(0, equals));
            const auto set = std::find_if(block.mFields.begin(), block.mFields.end(),
                [&](const BlockField& field) { return field.mName == name; });
            if (set != block.mFields.end())
                refuse(number,
                    std::format("a second \"{}\" in [{}], which line {} already sets", name, block.mName, set->mLine));

            block.mFields.push_back(BlockField{
                .mName = std::string(name), .mValue = std::string(trimmed(text.substr(equals + 1))), .mLine = number });
        }
    }

    BlockFile BlockFile::load(const std::filesystem::path& path)
    {
        std::string text;
        if (const Result<void, Platform::IoError> read = Platform::readWhole(path, text, Platform::sUnbounded);
            !read.isOk())
            throw std::runtime_error(
                "cannot read " + Files::pathToUnicodeString(path) + ": " + read.error().mCode.message());
        std::istringstream in(std::move(text));

        return BlockFile(in, Files::pathToUnicodeString(path));
    }

    void BlockFile::refuse(const std::size_t line, const std::string_view why) const
    {
        throw std::runtime_error(std::format("{}:{}: {}", mSource, line, why));
    }

    void BlockFile::refuseValue(const BlockField& field, const std::string_view what) const
    {
        refuse(field.mLine, std::format("{} \"{}\" {}", field.mName, field.mValue, what));
    }

    void BlockFile::refuseUnknown(const BlockField& field, const std::string_view kind) const
    {
        refuse(field.mLine, std::format("a {} has no field called \"{}\"", kind, field.mName));
    }

    void BlockFile::refuseRepeat(const Block& block, const Block& first, const std::string_view kind) const
    {
        refuse(block.mLine,
            std::format("a second {} called \"{}\", which line {} already defines", kind, block.mName, first.mLine));
    }

    float BlockFile::number(const BlockField& field) const
    {
        const std::optional<float> value = wholeNumber<float>(field.mValue);
        if (!value.has_value())
            refuseValue(field, "is not a number");

        return *value;
    }

    float BlockFile::positive(const BlockField& field, const std::string_view what) const
    {
        const float value = number(field);
        if (!(value > 0.0f))
            refuseValue(field, std::format("is not {}", what));

        return value;
    }

    float BlockFile::notNegative(const BlockField& field, const std::string_view what) const
    {
        const float value = number(field);
        if (!(value >= 0.0f))
            refuseValue(field, std::format("is not {}", what));

        return value;
    }

    Result<void, std::string_view> checkHour(const float hour)
    {
        if (!(hour >= 0.0f) || !(hour < 24.0f))
            return Err{ "is not from 0 up to but not including 24" };

        return {};
    }

    Result<void, std::string_view> checkDay(const std::int32_t day)
    {
        if (day < 0)
            return Err{ "is before the first day" };

        return {};
    }

    Result<void, std::string_view> checkWeather(const std::string_view weather)
    {
        // Checked where it is read rather than at the frame, as a mistyped view id is: a place that quietly stood
        // under another sky reports a number against a frame nobody asked for.
        if (!Rtx::weatherNamed(weather).has_value())
            return Err{ "is none of the weathers the content files name" };

        return {};
    }

    std::string listWeathers()
    {
        std::string list;
        for (std::size_t weather = 0; weather < Rtx::sWeatherCount; ++weather)
        {
            if (!list.empty())
                list += ", ";
            list += Rtx::nameOf(static_cast<Rtx::Weather>(weather));
        }

        return list;
    }

    float BlockFile::hour(const BlockField& field) const
    {
        const float value = number(field);
        if (const Result<void, std::string_view> checked = checkHour(value); !checked.isOk())
            refuseValue(field, checked.error());

        return value;
    }

    Rtx::Weather BlockFile::weather(const BlockField& field) const
    {
        const std::optional<Rtx::Weather> named = Rtx::weatherNamed(field.mValue);
        if (!named.has_value())
            refuseValue(field, checkWeather(field.mValue).error());

        return *named;
    }

    Misc::WorldPosition BlockFile::point(const BlockField& field) const
    {
        const std::optional<Misc::WorldPosition> value = parsePosition(field.mValue);
        if (!value.has_value())
            refuseValue(field, "is not three numbers separated by commas");

        return *value;
    }

    Rtx::AirClock BlockFile::air(const BlockField& field) const
    {
        const std::optional<Rtx::AirClock> value = parseAir(field.mValue);
        if (!value.has_value())
            refuseValue(field,
                "is not the sky's seconds from nought, the deck's scroll from nought up to but not including "
                "four, and the drift's two coordinates, separated by commas");

        return *value;
    }

    bool BlockFile::boolean(const BlockField& field) const
    {
        if (field.mValue != "true" && field.mValue != "false")
            refuseValue(field, "is not true or false");

        return field.mValue == "true";
    }

    std::int32_t BlockFile::day(const BlockField& field) const
    {
        const std::optional<std::int32_t> value = wholeNumber<std::int32_t>(field.mValue);
        if (!value.has_value())
            refuseValue(field, "is not a whole number of days");
        if (const Result<void, std::string_view> checked = checkDay(*value); !checked.isOk())
            refuseValue(field, checked.error());

        return *value;
    }

    std::string BlockFile::weaponId(const BlockField& field) const
    {
        if (field.mValue.empty())
            refuseValue(field, "names no weapon");

        return field.mValue;
    }

    bool BlockFile::readPlace(const BlockField& field, Place& place) const
    {
        if (field.mName == "cell")
            place.mStand.mCell = CellAddress(field.mValue);
        else if (field.mName == "pos")
            place.mStand.mEye = point(field);
        else if (field.mName == "look")
            place.mStand.mLook = point(field);
        else if (field.mName == "note")
            place.mNote = field.mValue;
        else if (field.mName == "hour")
            place.mSky.mHour = hour(field);
        else if (field.mName == "weather")
            place.mSky.mWeather = weather(field);
        else if (field.mName == "air")
            place.mSky.mAir = air(field);
        else if (field.mName == "lamps")
            place.mStand.mLamps = boolean(field);
        else if (field.mName == "arms")
            place.mStand.mArms = weaponId(field);
        else
            return false;

        return true;
    }
}
