#include <array>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec2.hpp>

#include <apps/components_tests/rtx/support/refusal.hpp>
#include <apps/rtxtool/instruments/numberof.hpp>
#include <apps/rtxtool/model/blockfile.hpp>
#include <apps/rtxtool/model/place.hpp>
#include <apps/rtxtool/model/viewfile.hpp>
#include <components/measures/worldposition.hpp>
#include <components/rtx/world/frameworld.hpp>

namespace RtxTool {
namespace {
TEST(RtxBlockFileTest, aListOfNamesLosesItsSpacingAndItsEmptyEntries) {
    EXPECT_EQ(splitNames("balmora,vivec"), (std::vector<std::string>{ "balmora", "vivec" }));
    EXPECT_EQ(splitNames("  balmora ,\tvivec  "), (std::vector<std::string>{ "balmora", "vivec" }));

    // A line of a file saved on Windows ends in a carriage return, and the last name is
    // not "vivec\r".
    EXPECT_EQ(splitNames("balmora,vivec\r"), (std::vector<std::string>{ "balmora", "vivec" }));

    // A trailing comma is what a list being edited looks like halfway through, and an empty
    // entry is not a view whose name is the empty string.
    EXPECT_EQ(splitNames("balmora,,vivec,"), (std::vector<std::string>{ "balmora", "vivec" }));
    EXPECT_EQ(splitNames("one"), (std::vector<std::string>{ "one" }));
    EXPECT_TRUE(splitNames("").empty());
    EXPECT_TRUE(splitNames("  ,  ").empty());
}

BlockFile readBlocks(const std::string& text) {
    std::istringstream in(text);
    return BlockFile(in, "places.cfg");
}

std::string refusal(const std::string& text) {
    return Rtx::Testing::refusalOf([&] { readBlocks(text); });
}

/// The views in `text`, read the way `--list-views` reads them.
std::vector<View> viewsOf(const std::string& text) {
    return readViews(readBlocks(text));
}

/// A point is three numbers and an air four, and nothing else, spaces around each allowed;
/// anything else is none, the empty text among it, and the caller says so in its own words.
TEST(RtxBlockFileTest, aPointAndAnAirAreTheirNumbersAndNothingElse) {
    EXPECT_EQ(parsePosition("1,-2.5,3"), Measures::WorldPosition(1.0, -2.5, 3.0));
    EXPECT_EQ(parsePosition(" -8292, -73376 ,320 "), Measures::WorldPosition(-8292.0, -73376.0, 320.0));

    // **To the double the text spells**: a hundred cells out a float steps by a sixteenth, and would
    // read this x as -966,934.375.
    EXPECT_EQ(
        parsePosition("-966934.37109375,94475.6875,8477.25"),
        Measures::WorldPosition(-966934.37109375, 94475.6875, 8477.25)
    );

    // **And no further than a float reaches**, 3.4028235e38, where the game's own place of a body ends.
    EXPECT_EQ(parsePosition("0,0,-3.4e38"), Measures::WorldPosition(0.0, 0.0, -3.4e38));
    for (const std::string_view text : { "", "1,2", "1,2,3,", "1,,3", "1,2,3,4", "a,b,c", "1,2,3x", ",,", "inf,0,0",
             "0,nan,0", "0,0,1e39", "0,0,3.5e38", "-3.5e38,0,0" }) {
        EXPECT_FALSE(parsePosition(text).has_value()) << '"' << text << '"';
    }

    // Read straight to a float: 1 + 2^-24 is halfway between 1 and the float after it, and
    // this text lies past it by less than a double's step, so read through a double it
    // would land on the halfway point and round to even, to 1.
    EXPECT_EQ(numberOf<float>("1.00000005960464477550"), 1.00000011920928955078125f);
    EXPECT_EQ(numberOf<float>("1e3"), 1000.0f);
    for (const std::string_view text : { " 1", "1 ", "+", "1e" }) {
        EXPECT_FALSE(numberOf<float>(text).has_value()) << '"' << text << '"';
    }

    // An air is four numbers in the ranges its clocks keep, the seconds and the drift read at
    // double precision: 36000.123456789 is no float, whose nearest is 36000.125.
    const std::optional<Rtx::AirClock> air = parseAir(" 36000.123456789, 1.25 ,-2041.5,5432.000001");
    ASSERT_TRUE(air.has_value());
    EXPECT_EQ(air->mSky.mSeconds, 36000.123456789);
    EXPECT_EQ(air->mSky.mCloudScroll, 1.25f);
    EXPECT_EQ(air->mCarried, glm::dvec2(-2041.5, 5432.000001));

    for (const std::string_view text :
        { "", "1,2,3", "1,2,3,4,5", "a,0,0,0", "-1,0,0,0", "0,4,0,0", "0,-0.5,0,0", "0,0,,0", "0,0,inf,0" }) {
        EXPECT_FALSE(parseAir(text).has_value()) << '"' << text << '"';
    }

    EXPECT_EQ(trimmed(" \tcell = 0,0\r"), "cell = 0,0");
    EXPECT_EQ(trimmed("  "), "");
}

/// **Blocks come back in the order they were written, and a name written twice is two blocks**,
/// where a map keyed by section would sort them and merge two sections' fields.
TEST(RtxBlockFileTest, blocksKeepTheFilesOrderAndARepeatedNameIsTwo) {
    const BlockFile file = readBlocks(
        "# a comment\n\n[zulu]\ncell = 1,1\n[alpha]\nnote = first\n\n[zulu]\nnote = again\n  weather = Rain "
        "\n"
    );

    ASSERT_EQ(file.getBlocks().size(), 3u);
    EXPECT_EQ(file.getBlocks()[0].mName, "zulu");
    EXPECT_EQ(file.getBlocks()[1].mName, "alpha");
    EXPECT_EQ(file.getBlocks()[2].mName, "zulu");
    EXPECT_EQ(file.getBlocks()[2].mLine, 8u);

    ASSERT_EQ(file.getBlocks()[0].mFields.size(), 1u) << "the second zulu's fields are its own";
    ASSERT_EQ(file.getBlocks()[2].mFields.size(), 2u);
    EXPECT_EQ(file.getBlocks()[2].mFields[1].mName, "weather");
    EXPECT_EQ(file.getBlocks()[2].mFields[1].mValue, "Rain") << "trimmed on both sides";
    EXPECT_EQ(file.getBlocks()[2].mFields[1].mLine, 10u);

    EXPECT_EQ(refusal("cell = 0,0\n"), "places.cfg:1: a field comes before the first [section]");
    EXPECT_EQ(refusal("[a]\n[b\n"), "places.cfg:2: a section's name is not closed by ]");
    EXPECT_EQ(
        refusal("[a]\ncell\n"), "places.cfg:2: \"cell\" is neither a [section], a field = value, nor a # comment"
    );

    // **One value a field**: a second `speed` lost and a second `pos` won, each by whichever
    // reader read it. A field of one name in two sections is two fields.
    EXPECT_EQ(
        refusal("[a]\nspeed = 1\nnote = x\nspeed = 2\n"),
        "places.cfg:4: a second \"speed\" in [a], which line 2 already sets"
    );
    EXPECT_EQ(readBlocks("[a]\nspeed = 1\n[b]\nspeed = 2\n").getBlocks().size(), 2u);

    // A name is kept to the space, and the line round it is not.
    EXPECT_EQ(readBlocks(" [a ] \n").getBlocks()[0].mName, "a ");
}

/// **A name is read back as it was written**, whatever stands at its ends, and is quoted only where it must be. One
/// written by hand may be quoted or not.
TEST(RtxBlockFileTest, aNameIsReadBackToTheSpace) {
    const auto read = [](const std::string& value) {
        const BlockFile file = readBlocks("[a]\ncell = " + value + "\n");
        return file.name(file.getBlocks()[0].mFields[0]);
    };
    const std::array<std::pair<const char*, const char*>, 9> names{ { { "Shrine", "Shrine" },
        { "Balmora, Guild of Mages", "Balmora, Guild of Mages" }, { "Shrine ", "\"Shrine \"" },
        { "\tShrine", "\"\tShrine\"" }, { " ", "\" \"" }, { "", "" }, { "\"Shrine\"", "\"\"Shrine\"\"" },
        { "The \"Shrine\"", "The \"Shrine\"" }, { "\"", "\"" } } };
    for (const auto& [name, written] : names) {
        SCOPED_TRACE(name);
        EXPECT_EQ(describeName(name), written);
        EXPECT_EQ(read(describeName(name)), name);
    }
    EXPECT_EQ(read("\"Shrine\""), "Shrine");
}

/// The views keep the file's order, which is what `--list-views` prints, and a view file
/// that names one view twice is refused by the second's line rather than running one of them.
TEST(RtxBlockFileTest, theViewsKeepTheFilesOrderAndARepeatedViewIsRefused) {
    const std::vector<View> views = viewsOf("[zulu]\ncell = 1,1\n[alpha]\ncell = 2,2\n[mike]\ncell = 3,3\n");
    ASSERT_EQ(views.size(), 3u);
    EXPECT_EQ(views[0].mPlace.mName, "zulu");
    EXPECT_EQ(views[1].mPlace.mName, "alpha");
    EXPECT_EQ(views[2].mPlace.mName, "mike");

    try {
        viewsOf("[zulu]\ncell = 1,1\n[alpha]\ncell = 2,2\n[zulu]\ncell = 3,3\n");
        ADD_FAILURE() << "a view named twice was read";
    } catch (const std::runtime_error& error) {
        EXPECT_TRUE(
            std::string_view(error.what()).ends_with(":5: a second view called \"zulu\", which line 1 already defines")
        ) << error.what();
    }
}

/// One parser a field, whichever schema reads it: an hour, a weather, a point, a boolean and
/// a day each say what they are not, quoted whole, at the field's own line.
TEST(RtxBlockFileTest, theFieldParsersRefuseWhatTheyAreNot) {
    const BlockFile file
        = readBlocks("[a]\nhour = 24\nweather = Drizzle\npos = 1,2\nsettled = yes\nday = -1\nspeed = 0\nwhen = 6.5\n");
    const std::vector<BlockField>& fields = file.getBlocks()[0].mFields;

    const auto refused = [](const auto& read) {
        try {
            read();
        } catch (const std::runtime_error& error) {
            return std::string(error.what());
        }
        return std::string("nothing was refused");
    };

    EXPECT_EQ(
        refused([&] { file.hour(fields[0]); }), "places.cfg:2: hour \"24\" is not from 0 up to but not including 24"
    );
    EXPECT_EQ(
        refused([&] { file.weather(fields[1]); }),
        "places.cfg:3: weather \"Drizzle\" is none of the weathers the content files name"
    );
    EXPECT_EQ(
        refused([&] { file.point(fields[2]); }), "places.cfg:4: pos \"1,2\" is not three numbers separated by commas"
    );
    EXPECT_EQ(refused([&] { file.boolean(fields[3]); }), "places.cfg:5: settled \"yes\" is not true or false");
    EXPECT_EQ(refused([&] { file.day(fields[4]); }), "places.cfg:6: day \"-1\" is before the first day");
    EXPECT_EQ(refused([&] { file.positive(fields[5], "a speed"); }), "places.cfg:7: speed \"0\" is not a speed");
    EXPECT_EQ(file.hour(fields[6]), 6.5f);
}
} // namespace
} // namespace RtxTool
