#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include <gtest/gtest.h>

#include <osg/GL>
#include <osg/Image>
#include <osg/Texture> // IWYU pragma: keep: the S3TC and BPTC formats, which Windows's gl.h lacks
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/bc7block.hpp>
#include <apps/components_tests/rtx/support/pooledchain.hpp>
#include <components/contentstore/key.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/rtx/image/imagefacts.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/preprocess/contentcodec.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/shape/shapepass.hpp>
#include <components/rtx/preprocess/texture/chainpass.hpp>
#include <components/rtx/preprocess/texture/conversionpass.hpp>
#include <components/rtx/preprocess/texture/filefactspass.hpp>

namespace Rtx
{
    namespace
    {
        /// What a stored pass computed, as its codec files it, hashed: one output's word.
        template <class Output>
        std::uint64_t digestOf(const Output& output)
        {
            Misc::ByteBuffer payload;
            ContentCodec<Output>::encode(output, payload);
            ContentStore::Digest digest("guard", 0);
            digest.add(std::span<const std::byte>(payload));
            return digest.getKey().mHash[0];
        }

        /// A unit cube whose corners average its three faces' normals, every face two triangles: what
        /// the split cuts at every edge. **Its cut normals are the faces' axes exactly**, a piece's two
        /// triangles being coplanar, so no system's `acos` moves the digest by its last bit.
        struct SmoothCube
        {
            std::array<osg::Vec3f, 8> mPositions;
            std::array<osg::Vec3f, 8> mNormals;
            std::array<std::uint32_t, 36> mTriangles{ 0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1,
                6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7 };

            SmoothCube()
            {
                for (std::uint32_t vertex = 0; vertex < 8; ++vertex)
                {
                    const float x = (vertex == 1 || vertex == 2 || vertex == 5 || vertex == 6) ? 1.0f : 0.0f;
                    const float y = (vertex == 2 || vertex == 3 || vertex == 6 || vertex == 7) ? 1.0f : 0.0f;
                    const float z = vertex >= 4 ? 1.0f : 0.0f;
                    mPositions[vertex] = osg::Vec3f(x, y, z);
                    osg::Vec3f normal(x * 2.0f - 1.0f, y * 2.0f - 1.0f, z * 2.0f - 1.0f);
                    normal.normalize();
                    mNormals[vertex] = normal;
                }
            }
        };

        /// A 2x2 RGBA8 image of `bytes`, carrying a second level of `second` where it is given.
        osg::ref_ptr<osg::Image> makeImage(
            const std::array<std::uint8_t, 16>& bytes, const std::vector<std::uint8_t>& second = {})
        {
            osg::ref_ptr<osg::Image> image = new osg::Image;
            auto* data = new std::uint8_t[bytes.size() + second.size()];
            std::memcpy(data, bytes.data(), bytes.size());
            if (!second.empty())
                std::memcpy(data + bytes.size(), second.data(), second.size());
            image->setImage(2, 2, 1, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, data, osg::Image::USE_NEW_DELETE);
            if (!second.empty())
                image->setMipmapLevels(osg::Image::MipmapDataType{ static_cast<std::uint32_t>(bytes.size()) });
            image->setFileName("textures/tx_guard.dds");
            return image;
        }

        /// A 4x4 BC1 image of two levels: its finest one block between (132, 130, 255) and black, its
        /// indices every one of the four, and its second level black.
        osg::ref_ptr<osg::Image> makeBlockImage()
        {
            const std::uint8_t bytes[] = { 0x1f, 0x84, 0x00, 0x00, 0x1b, 0x6c, 0xb1, 0xe4, //
                0, 0, 0, 0, 0, 0, 0, 0 };
            osg::ref_ptr<osg::Image> image = new osg::Image;
            auto* data = new std::uint8_t[sizeof(bytes)];
            std::memcpy(data, bytes, sizeof(bytes));
            image->setImage(4, 4, 1, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_COMPRESSED_RGB_S3TC_DXT1_EXT, GL_UNSIGNED_BYTE,
                data, osg::Image::USE_NEW_DELETE);
            image->setMipmapLevels(osg::Image::MipmapDataType{ 8 });
            image->setFileName("textures/tx_guard_block.dds");
            return image;
        }

        /// The block the image tests share (`Testing::sharedBc7Block`) as a four-by-four sheet of BC7.
        osg::ref_ptr<osg::Image> makeBc7Image()
        {
            const std::array<std::byte, 16> block = Testing::sharedBc7Block();
            auto* data = new std::uint8_t[block.size()];
            std::memcpy(data, block.data(), block.size());
            osg::ref_ptr<osg::Image> image = new osg::Image;
            image->setImage(4, 4, 1, GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM, GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM,
                GL_UNSIGNED_BYTE, data, osg::Image::USE_NEW_DELETE);
            image->setFileName("textures/tx_shared_bc7.dds");
            return image;
        }

        /// **Every stored pass's version is held to what it computes**: each runs over fixed inputs,
        /// and the digest of what its codec files is recorded beside the version it is filed under, its
        /// pass's or its encoding's. An output that moves while the version stays fails here, so a
        /// forgotten bump cannot hand a store's old output to a new build (`docs/architecture.md`, "A
        /// pass's version is held by a test"). **Where this fails, raise the version of what moved, a
        /// texture pass's to one past the highest of its encodings', and record both again**: the store
        /// files every output of the new version apart from the old, and leaves the other encodings'
        /// where they are.
        TEST(RtxPassVersionsTest, everyStoredPassComputesWhatItsVersionRecords)
        {
            ContentPreprocessor content;

            const SmoothCube cube;
            std::vector<std::uint32_t> kept;
            std::vector<osg::Vec3f> normals;
            std::vector<std::uint32_t> sources;
            ShapePass::Output shape{ .mKept = kept, .mNormals = normals, .mSources = sources };
            content.shape(ShapePass::Input{ .mPositions = cube.mPositions,
                              .mNormals = cube.mNormals,
                              .mTriangles = cube.mTriangles,
                              .mSplits = true },
                shape);
            ASSERT_EQ(sources.size(), 16u) << "the cube was not split";

            const std::array<std::uint8_t, 16> paint{ 255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 0, 255, 255, 255,
                255 };
            const osg::ref_ptr<osg::Image> painted = makeImage(paint);
            const ImageFacts facts = content.facts(*painted);
            ASSERT_TRUE(facts.mReachesSolid);

            const std::array<std::uint8_t, 16> heights{ 128, 128, 255, 0, 128, 136, 255, 0, 120, 128, 247, 100, 112,
                128, 251, 200 };
            const MadeChain chain = *Testing::chainOf(content,
                ChainPass::Input{
                    .mImage = *makeImage(heights, { 0, 0, 0, 0 }), .mEncoding = TextureEncoding::Normal });
            ASSERT_EQ(chain.mForm, ChainForm::Bc7);
            const MadeChain data = *Testing::chainOf(
                content, ChainPass::Input{ .mImage = *makeBlockImage(), .mEncoding = TextureEncoding::Data });
            ASSERT_EQ(data.mForm, ChainForm::Own);
            const ImageFacts heightFacts = content.facts(*makeImage(heights));
            const ImageFacts bc7Facts = content.facts(*makeBc7Image());
            ASSERT_FALSE(bc7Facts.mReachesSolid) << "the shared BC7 block's alpha peaks at 254";
            const MadeChain converted = *Testing::chainOf(content,
                ConversionPass::Input{ .mImage = *painted,
                    .mPartner = *makeImage(heights),
                    .mEncoding = TextureEncoding::ConvertedSpecular });
            ASSERT_EQ(converted.mForm, ChainForm::Bc7);
            const MadeChain colour = *Testing::chainOf(
                content, ChainPass::Input{ .mImage = *painted, .mEncoding = TextureEncoding::Colour });
            ASSERT_EQ(colour.mForm, ChainForm::Bc7) << "a colour that carried no chain";
            const MadeChain convertedColour = *Testing::chainOf(content,
                ConversionPass::Input{ .mImage = *painted,
                    .mPartner = *makeImage(heights),
                    .mEncoding = TextureEncoding::ConvertedColour });
            ASSERT_EQ(convertedColour.mForm, ChainForm::Bc7);

            struct Recorded
            {
                const char* mPass;
                std::uint32_t mVersion;
                std::uint64_t mDigest;
            };
            const std::array computed{
                Recorded{ "shape", ShapePass::sVersion, digestOf(shape) },
                Recorded{ "file facts", FileFactsPass::sVersion, digestOf(facts) },
                Recorded{ "normal chain", ChainPass::sVersions[2], digestOf(chain) },
                Recorded{ "data chain", ChainPass::sVersions[1], digestOf(data) },
                Recorded{ "heights' facts", FileFactsPass::sVersion, digestOf(heightFacts) },
                Recorded{ "BC7 facts", FileFactsPass::sVersion, digestOf(bc7Facts) },
                Recorded{ "converted specular", ConversionPass::sVersions[1], digestOf(converted) },
                Recorded{ "colour chain", ChainPass::sVersions[0], digestOf(colour) },
                Recorded{ "converted colour", ConversionPass::sVersions[0], digestOf(convertedColour) },
            };
            const std::array recorded{
                Recorded{ "shape", 5, 0xfe8b49f90aed1c6d },
                Recorded{ "file facts", 4, 0xfc2f46fb54ca4255 },
                Recorded{ "normal chain", 8, 0x49e28ea38c0ba847 },
                Recorded{ "data chain", 8, 0x6bf8b7518c018d9e },
                Recorded{ "heights' facts", 4, 0xb0b083362a51583c },
                Recorded{ "BC7 facts", 4, 0xc9d168acff85c765 },
                Recorded{ "converted specular", 6, 0xed492221331d8e6e },
                Recorded{ "colour chain", 8, 0xe658dfe00eb42eca },
                Recorded{ "converted colour", 6, 0xa36abf8ab8b23d14 },
            };
            for (std::size_t at = 0; at < computed.size(); ++at)
            {
                EXPECT_EQ(computed[at].mVersion, recorded[at].mVersion)
                    << computed[at].mPass << ": a version raised without its digest recorded again";
                EXPECT_EQ(computed[at].mDigest, recorded[at].mDigest)
                    << computed[at].mPass << ": the output moved under version " << computed[at].mVersion << ", 0x"
                    << std::hex << computed[at].mDigest;
            }
        }

        /// A pass of one version, and one that states a version a class, as a texture pass states one an encoding.
        struct OneVersion
        {
            struct Input
            {
            };
            using Output = std::uint32_t;

            static constexpr ContentPassId sPass = ContentPassId::Shape;
            static constexpr std::uint32_t sVersion = 5;

            void digest(const Input& /*input*/, ContentStore::Digest& /*digest*/) {}
            void run(const Input& /*input*/, Output& /*output*/) {}
        };

        struct AVersionAClass
        {
            struct Input
            {
                std::size_t mClass = 0;
            };
            using Output = std::uint32_t;

            static constexpr ContentPassId sPass = ContentPassId::Chain;
            static constexpr std::array<std::uint32_t, 2> sVersions{ 3, 7 };
            static constexpr std::uint32_t sVersion = 7;
            static constexpr std::uint32_t versionOf(const Input& input) { return sVersions[input.mClass]; }

            void digest(const Input& /*input*/, ContentStore::Digest& /*digest*/) {}
            void run(const Input& /*input*/, Output& /*output*/) {}
        };

        /// **An output is filed under its class's version where its pass states a version a class**, and under the
        /// pass's one where it states one: 3 for the first class and 7 for the second, beside a pass at 5; and the
        /// versions that stand for the two together are every one of them, 5, 3 and 7, where the passes' own, 5 and
        /// 7, said nothing of a class that moved under the highest.
        TEST(RtxPassVersionsTest, anOutputIsFiledUnderItsClasssVersion)
        {
            EXPECT_EQ(entryVersionOf<OneVersion>(OneVersion::Input{}), 5u);
            EXPECT_EQ(entryVersionOf<AVersionAClass>(AVersionAClass::Input{ .mClass = 0 }), 3u);
            EXPECT_EQ(entryVersionOf<AVersionAClass>(AVersionAClass::Input{ .mClass = 1 }), 7u);
            constexpr auto both = ContentPassVersions<OneVersion, AVersionAClass>::sOfEntries;
            EXPECT_EQ(both, (std::array<std::uint32_t, 3>{ 5, 3, 7 }));
        }
    }
}
