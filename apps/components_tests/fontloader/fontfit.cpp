#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <MyGUI_FontData.h>
#include <MyGUI_FontManager.h>
#include <MyGUI_IFont.h>
#include <MyGUI_ITexture.h>
#include <MyGUI_ResourceManager.h>
#include <MyGUI_ResourceTrueTypeFont.h>

#include <apps/components_tests/rtx/support/guiinstance.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/constrainedfilestream.hpp>
#include <components/fontloader/interfacefonts.hpp>
#include <components/myguirtx/slottexture.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/pathutil.hpp>

namespace Gui {
namespace {
/// Every TrueType font the loader makes of `files/data`: each face, and its book font.
constexpr std::array<std::string_view, 6> sFonts{ "DefaultFont", "ScrollFont", "MonoFont", "Journalbook DefaultFont",
    "Journalbook ScrollFont", "Journalbook MonoFont" };

MyGUI::IFont& fontNamed(std::string_view name) {
    MyGUI::IFont* const font = MyGUI::FontManager::getInstance().getByName(name);
    EXPECT_NE(font, nullptr) << name;
    return *font;
}

Rtx::GuiSlot slotOf(MyGUI::IFont& font) {
    return dynamic_cast<const MyGUIRtx::SlotTexture&>(*font.getTextureFont()).getSlot();
}

/// A glyph as a text reads it, of the code point it is asked for.
struct Glyph {
    MyGUI::Char mAsked = 0;
    MyGUI::GlyphInfo mInfo;

    bool operator==(const Glyph& other) const {
        const MyGUI::GlyphInfo& a = mInfo;
        const MyGUI::GlyphInfo& b = other.mInfo;
        return mAsked == other.mAsked && a.codePoint == b.codePoint && a.width == b.width && a.height == b.height
            && a.advance == b.advance && a.bearingX == b.bearingX && a.bearingY == b.bearingY && a.uvRect == b.uvRect;
    }
};

/// What a font's rasterization comes to, as far as anything drawn with it reads: every code point
/// it says it has a glyph for, MyGUI's own five among them.
struct Raster {
    std::int32_t mHeight = 0;
    std::int32_t mAtlasWidth = 0;
    std::int32_t mAtlasHeight = 0;
    std::vector<Glyph> mGlyphs;

    bool operator==(const Raster&) const = default;
};

Raster rasterOf(MyGUI::IFont& font) {
    Raster raster{ .mHeight = font.getDefaultHeight(),
        .mAtlasWidth = font.getTextureFont()->getWidth(),
        .mAtlasHeight = font.getTextureFont()->getHeight(),
        .mGlyphs = {} };
    for (const auto& [first, last] : dynamic_cast<const MyGUI::ResourceTrueTypeFont&>(font).getCodePointRanges()) {
        // By the offset, as the last code point there is, the missing glyph's, is the type's largest number.
        for (MyGUI::Char offset = 0; offset <= last - first; ++offset) {
            const MyGUI::Char at = first + offset;
            raster.mGlyphs.push_back({ .mAsked = at, .mInfo = *font.getGlyphInfo(at) });
        }
    }
    return raster;
}

std::array<Raster, sFonts.size()> rastersNow() {
    std::array<Raster, sFonts.size()> rasters;
    for (std::size_t at = 0; at < sFonts.size(); ++at) {
        rasters[at] = rasterOf(fontNamed(sFonts[at]));
    }
    return rasters;
}

/// **A fit rasterizes each font again in place, exactly as a load at the new scale has it.**
/// An interface loaded at 1 and fitted to 2, over the view a scale of 2 lays a 1024 × 768
/// frame out at, holds the same font objects, and every font reads as the one a load at 2
/// makes: its height, its atlas and every glyph. Each font is rasterized anew, into a
/// texture of its own, at a height the load at 1 did not have. A book font is not: it
/// follows the book layer's scale into the view times the raster, which is the frame over
/// the layer, and the frame stayed.
TEST(FontFitTest, aFitRasterizesEachFontAgainInPlaceAsALoadAtTheNewScaleHasIt) {
    std::array<Raster, sFonts.size()> loadedAtTwo;
    {
        const Rtx::Testing::GuiInstance gui({ .mScale = 2.0f });
        loadedAtTwo = rastersNow();
    }

    Rtx::Testing::GuiInstance gui({ .mScale = 1.0f });
    std::array<MyGUI::IFont*, sFonts.size()> fonts{};
    std::array<Rtx::GuiSlot, sFonts.size()> slots;
    for (std::size_t at = 0; at < sFonts.size(); ++at) {
        fonts[at] = &fontNamed(sFonts[at]);
        slots[at] = slotOf(*fonts[at]);
    }
    const std::array<Raster, sFonts.size()> loadedAtOne = rastersNow();

    gui.getFonts().fit(
        FontFit{ .mRaster = 2.0f, .mView = MyGUI::IntSize(512, 384), .mFontSize = gui.getFonts().getFontSize() }
    );

    const std::array<Raster, sFonts.size()> fitted = rastersNow();
    for (std::size_t at = 0; at < sFonts.size(); ++at) {
        const bool book = sFonts[at].starts_with("Journalbook");
        EXPECT_EQ(&fontNamed(sFonts[at]), fonts[at]) << sFonts[at] << " is another object";
        EXPECT_TRUE(fitted[at] == loadedAtTwo[at]) << sFonts[at] << " is not what a load at 2 makes";
        EXPECT_EQ(slotOf(*fonts[at]) != slots[at], !book) << sFonts[at];
        EXPECT_EQ(loadedAtOne[at].mHeight != loadedAtTwo[at].mHeight, !book) << sFonts[at];
    }
}

/// **A fit to another font size sets each font at it in place, as a load at that size has
/// it**: an interface loaded at 16 points and fitted to 18 over the same view holds the same
/// font objects, each rasterized anew into a texture of its own, and every font reads as the
/// one a load at 18 makes, the book fonts included, whose resolution stays where their size
/// moves. A load at 16 and one at 18 differ in every font's height.
TEST(FontFitTest, aFitToAnotherFontSizeSetsEachFontAtItAsALoadAtThatSizeHasIt) {
    std::array<Raster, sFonts.size()> loadedAtEighteen;
    {
        const Rtx::Testing::GuiInstance gui({ .mFontSize = 18 });
        loadedAtEighteen = rastersNow();
    }

    Rtx::Testing::GuiInstance gui({ .mFontSize = 16 });
    std::array<MyGUI::IFont*, sFonts.size()> fonts{};
    std::array<Rtx::GuiSlot, sFonts.size()> slots;
    for (std::size_t at = 0; at < sFonts.size(); ++at) {
        fonts[at] = &fontNamed(sFonts[at]);
        slots[at] = slotOf(*fonts[at]);
    }
    const std::array<Raster, sFonts.size()> loadedAtSixteen = rastersNow();

    FontFit fit = gui.getFonts().getFit();
    fit.mFontSize = 18;
    gui.getFonts().fit(fit);

    EXPECT_EQ(gui.getFonts().getFontSize(), 18);
    const std::array<Raster, sFonts.size()> fitted = rastersNow();
    for (std::size_t at = 0; at < sFonts.size(); ++at) {
        EXPECT_EQ(&fontNamed(sFonts[at]), fonts[at]) << sFonts[at] << " is another object";
        EXPECT_TRUE(fitted[at] == loadedAtEighteen[at]) << sFonts[at] << " is not what a load at 18 makes";
        EXPECT_NE(slotOf(*fonts[at]), slots[at]) << sFonts[at];
        EXPECT_NE(loadedAtSixteen[at].mHeight, loadedAtEighteen[at].mHeight) << sFonts[at];
    }
}

/// **A font is rasterized again only where its resolution moves**: a fit to the fit the fonts
/// are at makes no texture, and a fit that moves the view alone moves the book fonts alone,
/// which follow the book layer's scale into the view where a font follows the raster. A view
/// of a pixel or two puts a book font at the fewest dots an inch that make a pixel an em of
/// the font size, 72 over 16 rounded up to 5, where MyGUI threw: the two read the same.
TEST(FontFitTest, aFontIsRasterizedAgainOnlyWhereItsResolutionMoves) {
    Rtx::Testing::GuiInstance gui({ .mScale = 1.0f });
    std::array<Rtx::GuiSlot, sFonts.size()> slots;
    for (std::size_t at = 0; at < sFonts.size(); ++at) {
        slots[at] = slotOf(fontNamed(sFonts[at]));
    }

    const std::uint32_t asked = gui.getRenderer().mGuiAsked;
    gui.getFonts().fit(gui.getFonts().getFit());
    EXPECT_EQ(gui.getRenderer().mGuiAsked, asked) << "a fit to the same fit made a texture";

    gui.getFonts().fit(
        FontFit{ .mRaster = 1.0f, .mView = MyGUI::IntSize(2048, 1536), .mFontSize = gui.getFonts().getFontSize() }
    );
    for (std::size_t at = 0; at < sFonts.size(); ++at) {
        const bool book = sFonts[at].starts_with("Journalbook");
        EXPECT_EQ(slotOf(fontNamed(sFonts[at])) != slots[at], book) << sFonts[at];
    }

    gui.getFonts().fit(
        FontFit{ .mRaster = 1.0f, .mView = MyGUI::IntSize(1, 1), .mFontSize = gui.getFonts().getFontSize() }
    );
    const Raster onePixel = rasterOf(fontNamed("Journalbook DefaultFont"));
    gui.getFonts().fit(
        FontFit{ .mRaster = 1.0f, .mView = MyGUI::IntSize(1024, 768), .mFontSize = gui.getFonts().getFontSize() }
    );
    gui.getFonts().fit(
        FontFit{ .mRaster = 1.0f, .mView = MyGUI::IntSize(2, 2), .mFontSize = gui.getFonts().getFontSize() }
    );
    EXPECT_TRUE(rasterOf(fontNamed("Journalbook DefaultFont")) == onePixel);
}

/// **The glyphs MyGUI makes of no face are its own at the load and after every fit**: the
/// cursor a bar `ResourceTrueTypeFont::mCursorWidth`, 2 pixels, wide and the font's height
/// high, the selection's of no width, so a run of it shows no seam, and the tab the 8 pixels
/// each definition states. A build reads the code points the last build left, these among
/// them, and would give each the face's box for a glyph it lacks: the console's cursor.
TEST(FontFitTest, theGlyphsMyGuiMakesOfNoFaceAreItsOwnAtTheLoadAndAfterEveryFit) {
    const auto expectOwnGlyphs = [](std::string_view when) {
        for (const std::string_view name : sFonts) {
            MyGUI::IFont& font = fontNamed(name);
            const MyGUI::GlyphInfo& cursor = *font.getGlyphInfo(MyGUI::FontCodeType::Cursor);
            EXPECT_EQ(cursor.codePoint, MyGUI::FontCodeType::Cursor) << name << when;
            EXPECT_EQ(cursor.width, 2.0f) << name << when;
            EXPECT_EQ(cursor.height, static_cast<float>(font.getDefaultHeight())) << name << when;
            for (const MyGUI::Char selection : { MyGUI::FontCodeType::Selected, MyGUI::FontCodeType::SelectedBack }) {
                const MyGUI::GlyphInfo& selected = *font.getGlyphInfo(selection);
                EXPECT_EQ(selected.codePoint, selection) << name << when;
                EXPECT_EQ(selected.width, 0.0f) << name << when;
            }
            const MyGUI::GlyphInfo& tab = *font.getGlyphInfo(MyGUI::FontCodeType::Tab);
            EXPECT_EQ(tab.codePoint, MyGUI::FontCodeType::Tab) << name << when;
            EXPECT_EQ(tab.advance, 8.0f) << name << when;
        }
    };

    Rtx::Testing::GuiInstance gui({ .mScale = 1.0f });
    expectOwnGlyphs(" at the load");
    gui.getFonts().fit(
        FontFit{ .mRaster = 2.0f, .mView = MyGUI::IntSize(512, 384), .mFontSize = gui.getFonts().getFontSize() }
    );
    expectOwnGlyphs(" after a fit");
}

/// `DemonicLetters.ttf` with the two things of a face that no shipped font has where FreeType looks: a glyph for the
/// tab, and a pair of letters, A before V, set half an em closer.
std::string faceWithATabAndAPair() {
    Disk::FileSystem disk;
    const Files::IStreamPtr file = Files::openConstrainedFileStream(
        disk, std::filesystem::path{ OPENMW_PROJECT_SOURCE_DIR } / "files" / "data" / "fonts" / "DemonicLetters.ttf"
    );
    std::string face(std::istreambuf_iterator<char>(*file), {});

    // Big-endian numbers, as a TrueType file holds them.
    const auto numberAt = [&](std::size_t at, std::size_t bytes) {
        std::size_t number = 0;
        for (const char byte : std::string_view(face).substr(at, bytes)) {
            number = number << 8 | static_cast<std::uint8_t>(byte);
        }
        return number;
    };
    const auto bytesOf = [](std::initializer_list<std::size_t> shorts) {
        std::string bytes;
        for (const std::size_t number : shorts) {
            bytes.push_back(static_cast<char>(number >> 8 & 0xFF));
            bytes.push_back(static_cast<char>(number & 0xFF));
        }
        return bytes;
    };

    // The table directory: twelve bytes, then sixteen a table: its name, its sum, its place and its length.
    const auto entryOf = [&](std::string_view name) {
        std::size_t entry = 12;
        while (std::string_view(face).substr(entry, 4) != name) {
            entry += 16;
        }
        return entry;
    };

    // The font's Macintosh map has the tab, so the Unicode ones are pointed at it. The maps' entries: four bytes, then
    // eight an entry: its platform, its encoding and its place.
    const std::size_t maps = numberAt(entryOf("cmap") + 8, 4);
    std::string macintosh;
    for (std::size_t entry = 0; entry < numberAt(maps + 2, 2); ++entry) {
        if (numberAt(maps + 4 + 8 * entry, 2) == 1) {
            macintosh = face.substr(maps + 4 + 8 * entry + 4, 4);
        }
    }
    for (std::size_t entry = 0; entry < numberAt(maps + 2, 2); ++entry) {
        face.replace(maps + 4 + 8 * entry + 4, macintosh.size(), macintosh);
    }

    // A kerning table of the one pair, in the directory's entry of a table FreeType does not read. The Macintosh map
    // holds a glyph a byte, six bytes in, and an em of this face is 1024 units.
    const std::size_t glyphs = maps + numberAt(maps + 4 + 4, 4) + 6;
    const std::string kerning
        = bytesOf({ 0, 1, 0, 20, 1, 1, 6, 0, 0, numberAt(glyphs + 'A', 1), numberAt(glyphs + 'V', 1), 0x10000 - 512 });
    face.resize((face.size() + 3) / 4 * 4);
    const std::string place = bytesOf({ face.size() >> 16, face.size() & 0xFFFF, 0, kerning.size() });
    const std::size_t entry = entryOf("FFTM");
    face.replace(entry, 4, "kern");
    face.replace(entry + 8, place.size(), place);
    return face + kerning;
}

/// **What the loader decides for a font holds whatever its file says and its face has**: the tab is MyGUI's own glyph,
/// drawn as nothing, as wide as the file states or eight spaces where it states no width, and no pair is kerned. So it
/// is for a file that names the tab and asks for kerning, and for one that names nothing but its face, which has every
/// letter; at a load and after a fit, which reads as the load at the fit's scale does.
TEST(FontFitTest, whatTheLoaderDecidesHoldsWhateverAFontsFileSays) {
    struct Case {
        std::string_view mName;
        std::string_view mProperties;
        std::optional<float> mTabWidth;
    };

    constexpr std::array<Case, 2> cases{
        Case{ .mName = "a file that names all",
            .mProperties = R"(<Property key="TabWidth" value="8"/><Property key="Kerning" value="true"/>
                <Codes><Code range="0 126"/></Codes>)",
            .mTabWidth = 8.0f },
        Case{ .mName = "a file that names nothing", .mProperties = "", .mTabWidth = std::nullopt },
    };

    TestingOpenMW::VFSTestFile face(faceWithATabAndAPair());
    for (const Case& each : cases) {
        SCOPED_TRACE(each.mName);
        TestingOpenMW::VFSTestFile definition(
            std::format(
                R"(<MyGUI type="Resource" version="1.1"><Resource type="ResourceTrueTypeFont">
                <Property key="Source" value="DemonicLetters.ttf"/>{}</Resource></MyGUI>)",
                each.mProperties
            )
        );
        const auto setupAt = [&](float scale) {
            return Rtx::Testing::GuiSetup{ .mScale = scale,
                .mOverrides = { { VFS::Path::Normalized("fonts/demonicletters.omwfont"), &definition },
                    { VFS::Path::Normalized("fonts/demonicletters.ttf"), &face } } };
        };
        const auto expectDecided = [&](std::string_view when) {
            const MyGUI::IFont& font = fontNamed("ScrollFont");
            const MyGUI::GlyphInfo& tab = *font.getGlyphInfo(MyGUI::FontCodeType::Tab);
            const float space = font.getGlyphInfo(MyGUI::FontCodeType::Space)->advance;
            EXPECT_EQ(tab.codePoint, MyGUI::FontCodeType::Tab) << when;
            EXPECT_EQ(tab.width, 0.0f) << when;
            EXPECT_EQ(tab.advance, each.mTabWidth.value_or(8.0f * space)) << when;
            EXPECT_EQ(font.getGlyphInfo('A')->codePoint, MyGUI::Char{ 'A' }) << when;
            EXPECT_EQ(font.getGlyphInfo('V')->codePoint, MyGUI::Char{ 'V' }) << when;
            EXPECT_EQ(font.getKerning('A', 'V'), 0.0f) << when;
        };

        Raster loadedAtTwo;
        {
            const Rtx::Testing::GuiInstance gui(setupAt(2.0f));
            expectDecided("at the load");
            loadedAtTwo = rasterOf(fontNamed("ScrollFont"));
        }

        Rtx::Testing::GuiInstance gui(setupAt(1.0f));
        gui.getFonts().fit(
            FontFit{ .mRaster = 2.0f, .mView = MyGUI::IntSize(512, 384), .mFontSize = gui.getFonts().getFontSize() }
        );
        expectDecided("after a fit");
        EXPECT_TRUE(rasterOf(fontNamed("ScrollFont")) == loadedAtTwo);
    }
}

/// **A font whose file is missing is logged and left out, and the load goes on**: what a mod's
/// font naming a file it does not ship comes to. The default font's definition names a file
/// no data holds, and the scroll font, whose definition is the shipped one, still loads.
TEST(FontFitTest, aFontWhoseFileIsMissingIsLoggedAndTheLoadGoesOn) {
    TestingOpenMW::VFSTestFile definition(R"(<MyGUI type="Resource" version="1.1">
                <Resource type="ResourceTrueTypeFont">
                    <Property key="Source" value="Missing.ttf"/>
                </Resource>
            </MyGUI>)");

    testing::internal::CaptureStdout();
    {
        const Rtx::Testing::GuiInstance gui(
            { .mOverrides = { { VFS::Path::Normalized("fonts/mysticcards.omwfont"), &definition } } }
        );
        EXPECT_FALSE(MyGUI::ResourceManager::getInstance().isExist("DefaultFont"));
        EXPECT_TRUE(MyGUI::ResourceManager::getInstance().isExist("ScrollFont"));
    }
    const std::string log = testing::internal::GetCapturedStdout();
    EXPECT_NE(log.find("names fonts/missing.ttf, which is not found"), std::string::npos) << log;
}

/// **A fit reads nothing from the VFS**: each font's file is held from its load.
TEST(FontFitTest, aFitReadsNothingFromTheVfs) {
    Rtx::Testing::GuiInstance gui({ .mScale = 1.0f });
    const std::uint32_t reads = gui.getVfsReads();

    gui.getFonts().fit(
        FontFit{ .mRaster = 3.0f, .mView = MyGUI::IntSize(341, 256), .mFontSize = gui.getFonts().getFontSize() }
    );

    EXPECT_EQ(gui.getVfsReads(), reads);
    EXPECT_FALSE(slotOf(fontNamed("DefaultFont")).isNone()) << "the font did not rasterize";
}
} // namespace
} // namespace Gui
