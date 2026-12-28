#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include <gtest/gtest.h>

#include <MyGUI_FontData.h>
#include <MyGUI_FontManager.h>
#include <MyGUI_IFont.h>

#include <apps/components_tests/rtx/support/guiinstance.hpp>
#include <components/testing/util.hpp>
#include <components/toutf8/toutf8.hpp>
#include <components/vfs/pathutil.hpp>

namespace Gui
{
    namespace
    {
        template <class T>
        void append(std::string& bytes, const T& value)
        {
            bytes.append(reinterpret_cast<const char*>(&value), sizeof(value));
        }

        /// The space's advance, and its width of nothing, as the game's own fonts have them.
        constexpr float sSpaceAdvance = 6.0f;

        /// The width of the glyph in `slot`, no two alike, so a width names the slot it came from.
        constexpr float widthOf(std::size_t slot)
        {
            return slot == ' ' ? 0.0f : static_cast<float>(slot + 1);
        }

        /// A `.fnt` file whose picture is `fonts/test.tex`.
        std::string bitmapFont()
        {
            std::string bytes;
            append(bytes, 16.0f);
            append(bytes, std::int32_t{ 1 });
            append(bytes, std::int32_t{ 1 });
            std::array<char, 284> name{ 't', 'e', 's', 't' };
            append(bytes, name);
            for (std::size_t slot = 0; slot < 256; ++slot)
            {
                // Nothing, the four corners in the picture, the width and height, the kerning on the left and on the
                // right, and the ascent.
                const std::array<float, 14> glyph{ 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, widthOf(slot),
                    15.0f, 0.0f, slot == ' ' ? sSpaceAdvance : 0.0f, 14.0f };
                append(bytes, glyph);
            }
            return bytes;
        }

        std::string onePixel()
        {
            std::string bytes;
            append(bytes, std::int32_t{ 1 });
            append(bytes, std::int32_t{ 1 });
            append(bytes, std::uint32_t{ 0xFFFFFFFF });
            return bytes;
        }

        /// **A no-break space is drawn as a space, whatever the font has in its slot**: 0xA0 in the encoding of Russian
        /// content, where the game's font keeps a letter, and 0xFF in the one a Western font is read in, whose slot
        /// 0xA0 is the "á" it stays.
        TEST(BitmapFontTest, aNoBreakSpaceIsDrawnAsASpace)
        {
            for (const ToUTF8::FromType encoding : { ToUTF8::WINDOWS_1250, ToUTF8::WINDOWS_1251, ToUTF8::WINDOWS_1252 })
            {
                SCOPED_TRACE(encoding);
                TestingOpenMW::VFSTestFile font(bitmapFont());
                TestingOpenMW::VFSTestFile picture(onePixel());
                const Rtx::Testing::GuiInstance gui({ .mEncoding = encoding,
                    .mOverrides = { { VFS::Path::Normalized("fonts/mysticcards.fnt"), &font },
                        { VFS::Path::Normalized("fonts/test.tex"), &picture } } });

                MyGUI::IFont* const loaded = MyGUI::FontManager::getInstance().getByName("DefaultFont");
                ASSERT_NE(loaded, nullptr);
                for (const MyGUI::Char space : { MyGUI::Char{ ' ' }, MyGUI::Char{ 0x00A0 }, MyGUI::Char{ 0x202F } })
                {
                    SCOPED_TRACE(space);
                    EXPECT_EQ(loaded->getGlyphInfo(space)->width, 0.0f);
                    EXPECT_EQ(loaded->getGlyphInfo(space)->advance, sSpaceAdvance);
                }
                EXPECT_EQ(loaded->getGlyphInfo('A')->width, widthOf('A'));
                if (encoding == ToUTF8::WINDOWS_1252)
                    EXPECT_EQ(loaded->getGlyphInfo(0x00E1)->width, widthOf(0xA0));
            }
        }
    }
}
