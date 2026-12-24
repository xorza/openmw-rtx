#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC and BPTC formats, which Windows's gl.h lacks
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/bc7block.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <apps/components_tests/rtx/support/pooledchain.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/rtx/image/alphaimage.hpp>
#include <components/rtx/image/madelayout.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/shape/shapepass.hpp>
#include <components/rtx/preprocess/texture/chainadmission.hpp>
#include <components/rtx/preprocess/texture/chainpass.hpp>
#include <components/rtx/preprocess/texture/conversionpass.hpp>
#include <components/rtx/preprocess/texture/filefactspass.hpp>

namespace Rtx
{
    namespace
    {
        /// `width` by `height` of loose RGBA8, mid grey and opaque, with no chain.
        osg::ref_ptr<osg::Image> makeLoose(std::uint32_t width, std::uint32_t height)
        {
            return Testing::makeFlatImage("textures/tx_loose.dds", width, height, 128);
        }

        /// `width` by `height` of BC7 in its sRGB spelling with `levels` levels, every block the shared one
        /// (`Testing::sharedBc7Block`), as a file lays its levels back to back.
        osg::ref_ptr<osg::Image> makeBc7(std::uint32_t width, std::uint32_t height, std::uint32_t levels)
        {
            return Testing::makeBlockChain("textures/tx_bc7.dds", width, height, levels,
                GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, Testing::fileBytesOf(Testing::sharedBc7Block()));
        }

        /// **One rule names the form of every chain** (`ChainPass::formOf`), which a run and `shapeOfFile` both read.
        /// Swept over a palette block, BC7, a loose and a widened format, as a colour, data and a normal map, with and
        /// without a chain, small or not and cut or not: every format but BC7 takes the form the rule took before
        /// BC7 was read — in BC7 for a normal map, a loose file and a chainless file small or cut, in its own format
        /// for any other built chain without a cut, and nothing for a colour that carried its chain or a cut one —
        /// and BC7 keeps its finest wherever its chain is built, a normal map's aside, which is laid again as unit
        /// normals.
        TEST(RtxChainPassTest, oneRuleNamesTheFormOfEveryChain)
        {
            for (const TextureFormat format : { TextureFormat::Bc1RgbaSrgb, TextureFormat::Bc3Unorm,
                     TextureFormat::Bc7Srgb, TextureFormat::Bc7Unorm, TextureFormat::Rgba8Srgb, TextureFormat::Rgb565 })
                for (const TextureEncoding encoding :
                    { TextureEncoding::Colour, TextureEncoding::Data, TextureEncoding::Normal })
                    for (const bool chainless : { false, true })
                        for (const bool small : { false, true })
                            for (const bool cut : { false, true })
                            {
                                const bool built = encoding != TextureEncoding::Colour || chainless;
                                const bool loose = !layoutOf(format).isBlocked();
                                const bool wholeInBc7 = encoding == TextureEncoding::Normal || loose
                                    || (!isBc7(format) && chainless && (small || cut));
                                ChainForm expected = ChainForm::Stands;
                                if (wholeInBc7)
                                    expected = ChainForm::Bc7;
                                else if (isBc7(format))
                                    expected = built ? ChainForm::Own : ChainForm::Stands;
                                else if (built && !cut)
                                    expected = ChainForm::Own;
                                EXPECT_EQ(ChainPass::formOf(format, encoding, chainless, small, cut), expected)
                                    << nameOf(format) << ", encoding " << static_cast<std::int32_t>(encoding)
                                    << (chainless ? ", chainless" : "") << (small ? ", small" : "")
                                    << (cut ? ", cut" : "");
                            }

            // The arms BC7 adds, stated outright: a chainless colour small enough for BC7 keeps its finest, a colour
            // that carries its chain keeps it, and a normal map is made whole.
            EXPECT_EQ(
                ChainPass::formOf(TextureFormat::Bc7Srgb, TextureEncoding::Colour, true, true, false), ChainForm::Own);
            EXPECT_EQ(ChainPass::formOf(TextureFormat::Bc7Srgb, TextureEncoding::Colour, false, true, false),
                ChainForm::Stands);
            EXPECT_EQ(ChainPass::formOf(TextureFormat::Bc7Unorm, TextureEncoding::Normal, false, false, false),
                ChainForm::Bc7);
        }

        /// **A chainless BC7 colour keeps its finest as the file holds it**, its coarser levels made in BC7 under it:
        /// an 8-square file of four shared blocks is made in four levels, 8, 4, 2 and 1 texels a side, four blocks
        /// and a block each under them, `(4 + 1 + 1 + 1) × 16 = 112` bytes, the first 64 the file's own. **And a
        /// classic pair's base colour of it is made in BC7, its own format, from its finest**, which conversion paints
        /// anew: the same four levels, its first not the file's.
        TEST(RtxChainPassTest, aChainlessBc7ColourKeepsItsFinestAsTheFileHoldsIt)
        {
            const osg::ref_ptr<osg::Image> file = makeBc7(8, 8, 1);
            const ChainPass::Input input{ .mImage = *file, .mEncoding = TextureEncoding::Colour };
            ContentPreprocessor content(nullptr);
            const std::optional<MadeChain> made = Testing::chainOf(content, input);
            ASSERT_TRUE(made.has_value());
            EXPECT_EQ(made->mForm, ChainForm::Own);
            ASSERT_EQ(made->mBytes.size(), 112u);
            EXPECT_TRUE(ChainPass::fits(input, *made));
            EXPECT_TRUE(std::equal(made->mBytes.begin(), made->mBytes.begin() + 64,
                reinterpret_cast<const std::byte*>(file->data()))) // the file's bytes as bytes
                << "the finest as the file holds it";

            const osg::ref_ptr<osg::Image> specular = makeLoose(8, 8);
            const ConversionPass::Input converted{
                .mImage = *file, .mPartner = *specular, .mEncoding = TextureEncoding::ConvertedColour
            };
            const std::optional<MadeChain> base = Testing::chainOf(content, converted);
            ASSERT_TRUE(base.has_value());
            EXPECT_EQ(base->mForm, ChainForm::Own);
            ASSERT_EQ(base->mBytes.size(), 112u);
            EXPECT_TRUE(ConversionPass::fits(converted, *base));
            EXPECT_EQ(ConversionPass::madeLayout(converted, ChainForm::Own)->mFormat, TextureFormat::Bc7Srgb);
            EXPECT_FALSE(std::equal(base->mBytes.begin(), base->mBytes.begin() + 64,
                reinterpret_cast<const std::byte*>(file->data()))) // the file's bytes as bytes
                << "a base colour converted, and not the diffuse as it stands";
        }

        /// **A header tells the form its run will make**, a cut aside, which only the texels tell: a loose colour and a
        /// normal map in BC7, a chainless BC1 whole in BC7 where it is small, one block past `sLargestBc7ChainSide` in
        /// its own format, one with its chain as it stands, and a chainless BC7 under its own finest. Each run of the
        /// opaque files says the same of its texels.
        TEST(RtxChainPassTest, aHeaderTellsTheFormItsRunWillMake)
        {
            struct Case
            {
                osg::ref_ptr<osg::Image> mImage;
                TextureEncoding mEncoding;
                ChainForm mForm;
            };
            const auto bc1 = [](const std::uint32_t side, const std::uint32_t levels) {
                return Testing::makeBlockChain("textures/tx_block.dds", side, 4, levels,
                    GL_COMPRESSED_RGB_S3TC_DXT1_EXT, std::array<std::uint8_t, 8>{});
            };
            const std::vector<Case> cases{
                { makeLoose(8, 4), TextureEncoding::Colour, ChainForm::Bc7 },
                { makeLoose(8, 4), TextureEncoding::Normal, ChainForm::Bc7 },
                { bc1(sLargestBc7ChainSide, 1), TextureEncoding::Colour, ChainForm::Bc7 },
                { bc1(sLargestBc7ChainSide + 4, 1), TextureEncoding::Colour, ChainForm::Own },
                { bc1(8, 4), TextureEncoding::Colour, ChainForm::Stands },
                { makeBc7(8, 8, 1), TextureEncoding::Colour, ChainForm::Own },
            };
            for (std::size_t at = 0; at < cases.size(); ++at)
            {
                const ChainPass::Input input{ .mImage = *cases[at].mImage, .mEncoding = cases[at].mEncoding };
                EXPECT_EQ(ChainPass::formOfHeader(input), cases[at].mForm) << at;
                ContentPreprocessor content(nullptr);
                const std::optional<MadeChain> made = Testing::chainOf(content, input);
                ASSERT_TRUE(made.has_value()) << at;
                EXPECT_EQ(made->mForm, cases[at].mForm) << at;
            }
        }
    }
}
