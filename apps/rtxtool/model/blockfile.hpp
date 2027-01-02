#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <components/common/language/result.hpp>
#include <components/measures/worldposition.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/sky/weather.hpp>

namespace Disk {
class FileSystem;
}

namespace RtxTool {

/// The point `x,y,z` spells, with spaces around each number, or nothing where the text is
/// anything else, empty text included. **It writes no refusal**: the caller knows what was
/// being read and where, and quotes the text it was given whole.
std::optional<Measures::WorldPosition> parsePosition(std::string_view text);

/// The air's clocks `seconds, scroll, x, y` spells — the sky's seconds from nought, the deck's
/// scroll from nought up to but not including the four texture units it wraps at, and how far
/// the fog was carried east and north — or nothing where the text is anything else. Read at
/// double precision where the clock keeps one, so a moment written by `describeAir` is read
/// back to the bit. Writes no refusal, as `parsePosition` writes none.
std::optional<Rtx::AirClock> parseAir(std::string_view text);

/// `text` without the spaces, tabs and carriage returns around it.
std::string_view trimmed(std::string_view text);

/// Splits a comma-separated list, dropping the space around each name and any empty entry. One
/// splitter for every list this fork writes down, so a command line and a file cannot disagree
/// about a trailing comma.
std::vector<std::string> splitNames(std::string_view text);

/// `name` as a field's value that `BlockFile::name` reads back whole: in double quotes where a blank or a pair of
/// quotes at its ends would be lost. The content has cells whose names end in a space, and an editor strips one that
/// ends a line.
std::string describeName(std::string_view name);

/// One `field = value` line of a block, and the line it was written on.
struct BlockField {
    std::string mName;
    std::string mValue;
    std::size_t mLine = 0;
};

/// One `[name]` section and its fields, in the order they were written.
struct Block {
    /// All that stands between the brackets, spaces too.
    std::string mName;

    /// The line the section opens on, which a refusal of the whole block names.
    std::size_t mLine = 0;

    std::vector<BlockField> mFields{};
};

/// Whether `hour` is an hour of the day, and why not where it is not: the rule a view file and
/// the command line both refuse by, so a sky the line names is held to what a view's is.
Result<void, std::string_view> checkHour(float hour);

/// The last day a place can stand on, 2,700 years on: the game counts its days and its date in 32 bits, and a day
/// near their end would overflow them.
inline constexpr std::int32_t sLastDay = 1'000'000;

/// Whether `day` is a day of the game — days from the first, never before it nor past `sLastDay` — and why
/// not where it is not: the rule a view file and the command line both refuse by.
Result<void, std::string_view> checkDay(std::int32_t day);

/// The weather the content files name `weather`, or why it is none: the rule a view file and the command line
/// both refuse by. Where it is read and not at the frame, since a place that quietly stood under another sky
/// reports a number against a frame nobody asked for.
Result<Sky::Weather, std::string_view> readWeather(std::string_view weather);

/// The ten weathers, as the content files spell them, comma separated: what a refusal or a
/// help line lists.
std::string listWeathers();

/// A file of `[name]` sections and `field = value` lines, read in the order it was written: the views, the
/// suites and a film's keys are three schemas over this one reader, and a field they share is read by the one
/// parser below.
///
/// In order and whole, never through the settings parser, which keeps a map keyed by section and field: views
/// would come back sorted by name, and two sections of one name would be one (a window pressed twice at one
/// place writes two keys under one name). What a schema does with a repeated name is the schema's to say. Every
/// refusal names the file and the line, because a field misread is a picture of somewhere else.
class BlockFile {
public:
    /// Reads `in`, which `source` names in whatever is refused: blank lines and `#` comments
    /// are passed over, and anything else that is neither a `[name]` nor a `field = value`, a
    /// field before the first section, or a field a section sets twice, is refused.
    BlockFile(std::istream& in, std::string source);

    /// The same, from the file at `path`, which is refused where it cannot be read.
    static BlockFile load(Disk::FileSystem& disk, const std::filesystem::path& path);

    std::span<const Block> getBlocks() const { return mBlocks; }

    const std::string& getSource() const { return mSource; }

    /// Refuses what the file says at `line`, saying `why`.
    [[noreturn]] void refuse(std::size_t line, std::string_view why) const;

    /// Refuses `field`, quoted whole, as `what` it is not: `pos "1,2" is not three numbers
    /// separated by commas`.
    [[noreturn]] void refuseValue(const BlockField& field, std::string_view what) const;

    /// Refuses `field` as one `block`'s schema does not have, `kind` naming what the block is.
    [[noreturn]] void refuseUnknown(const BlockField& field, std::string_view kind) const;

    /// Refuses `block` for naming what an earlier one did, where a schema reads a name as one
    /// thing: `first` is the block that named it first.
    [[noreturn]] void refuseRepeat(const Block& block, const Block& first, std::string_view kind) const;

    /// The field parsers every schema shares. Each reads the whole value, under the classic
    /// locale, and refuses it by `refuseValue` where it is not what it says.
    float number(const BlockField& field) const;

    /// More than nought, as a speed or a length of time is.
    float positive(const BlockField& field, std::string_view what) const;

    /// Nought or more, as a rest is.
    float notNegative(const BlockField& field, std::string_view what) const;

    /// An hour of the day, from nought up to but not including twenty-four.
    float hour(const BlockField& field) const;

    /// One of the ten weathers the content files name, in any case, so nothing after the file
    /// meets a spelling at all.
    Sky::Weather weather(const BlockField& field) const;

    /// Three numbers separated by commas; an empty value is no point, and not one left unsaid.
    Measures::WorldPosition point(const BlockField& field) const;

    /// The air's clocks, as `parseAir` reads them.
    Rtx::AirClock air(const BlockField& field) const;

    /// `true` or `false`, which is how the settings spell one, so a block file and a settings
    /// file agree.
    bool boolean(const BlockField& field) const;

    /// A whole number of days from the one a new game begins on.
    std::int32_t day(const BlockField& field) const;

    /// A name the content gives, without the double quotes round it where it has them.
    std::string name(const BlockField& field) const;

    /// A weapon's id as the content files spell it, which only the game can resolve: here,
    /// anything but nothing.
    std::string weaponId(const BlockField& field) const;

private:
    std::string mSource;
    std::vector<Block> mBlocks;
};
} // namespace RtxTool
