#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <optional>
#include <vector>

#include <osg/Image>
#include <osg/ref_ptr>

#include <components/contentstore/key.hpp>
#include <components/rtx/image/alphaimage.hpp>
#include <components/rtx/image/chainbuild.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/preprocess/passkit/filekeys.hpp>
#include <components/rtx/preprocess/passkit/texelreads.hpp>

#include "chainpass.hpp"
#include "chainscratch.hpp"

namespace Rtx
{
    /// One texel of a classic pair as metal-roughness: Khronos' converter of the specular-glossiness
    /// workflow (`KHR_materials_pbrSpecularGlossiness`, "convert-between-workflows"), its colours in
    /// linear light.
    struct ConvertedTexel
    {
        /// The base colour, linear.
        osg::Vec3f mBase;

        float mMetal = 0.0f;
    };

    /// `diffuse` and `specular`, a classic pair's diffuse and highlight at one texel, as Khronos'
    /// `ConvertToMetallicRoughness` solves them: the metalness from the two's perceived brightness, a
    /// highlight under the dielectric's reflectance a dielectric, and the base colour the blend of what
    /// each answers for, weighed by the metalness squared.
    ConvertedTexel convertTexel(const osg::Vec3f& diffuse, const osg::Vec3f& specular);

    /// A classic pair's base colour or metal-roughness map, made of the pair's diffuse and its classic
    /// `_spec` (`docs/architecture.md`, "One specular layout, a classic map converted"): every
    /// texel of the job's own file converted with its partner's nearest texel (`convertTexel`), and the
    /// roughness the exponent's (`roughnessOfExponent`), the occlusion one. The whole chain is made to a
    /// texel from the converted finest: a base colour in the diffuse's own block format where it has one and
    /// no cut, and in BC7 otherwise; a metal-roughness map in BC7.
    ///
    /// **The key is everything the run reads**: the encoding and both files' keys (`FileKeys`), which read
    /// nothing of a header.
    class ConversionPass
    {
    public:
        struct Input
        {
            /// The slot's own file: the diffuse for a base colour, the `_spec` for a metal-roughness map.
            const osg::Image& mImage;

            /// The other file of the pair.
            const osg::Image& mPartner;

            /// `TextureEncoding::ConvertedColour` or `TextureEncoding::ConvertedSpecular`.
            TextureEncoding mEncoding{};

            /// Why a run reads each header's texels, where it must.
            TexelRead mWhy = TexelRead::File;
            TexelRead mPartnerWhy = TexelRead::Partner;

            /// Where a run leaves the slot's own file's texels it read, for a caller that reads them next, or null.
            osg::ref_ptr<const osg::Image>* mRead = nullptr;
        };

        using Output = MadeChain;

        /// @param build the chain build this pass and `ChainPass` share (`ChainPass`'s reason), which
        ///        reads the diffuse and then makes the converted chain.
        /// @param keys the keys of the preprocessor's files, and `reads` where it counts a header's texels read.
        ConversionPass(ChainBuild& build, FileKeys& keys, TexelReads& reads)
            : mChain(build)
            , mKeys(keys)
            , mReads(reads)
        {
        }

        static constexpr ContentPassId sPass = ContentPassId::Conversion;

        /// **A version an encoding**, the converted colour's and the converted specular's, as a chain's
        /// (`ChainPass::sVersions`).
        static constexpr std::array<std::uint32_t, 2> sVersions{ 6, 6 };
        static constexpr std::uint32_t sVersion = std::ranges::max(sVersions);

        static constexpr std::uint32_t versionOf(const Input& input)
        {
            assert((input.mEncoding == TextureEncoding::ConvertedColour
                       || input.mEncoding == TextureEncoding::ConvertedSpecular)
                && "a file's own chain, which the chain pass makes");
            return sVersions[input.mEncoding == TextureEncoding::ConvertedColour ? 0 : 1];
        }

        void digest(const Input& input, ContentStore::Digest& digest);
        void run(const Input& input, Output& output);

        /// Where a chain of `form` made of `input`'s own file lays its levels, read off its header
        /// alone: whole to a texel, in BC7, or in the file's own block format for a base colour; nothing
        /// for any other form (`ChainPass::madeLayout`).
        static std::optional<MadeLayout> madeLayout(const Input& input, ChainForm form);

        /// Where `output`'s payload's segments end (`ChainPass::segmentEndsOf`).
        static void segmentEndsOf(const Input& input, const Output& output, std::vector<std::uint64_t>& ends);

        /// Whether `output` can be a run of `input`'s (`ChainPass::fits`).
        static bool fits(const Input& input, const Output& output);

        /// What a run of `input` holds of each buffer at most, read off its two images' headers alone
        /// (`ChainPass::scratchOf`): both files laid, the `_spec`'s exponents, band and highlights, the
        /// converted level, the larger of its two builds, and the chain it makes.
        static ChainScratch scratchOf(const Input& input);

        /// What its own buffers hold now, the build's aside.
        ChainScratch capacity() const;

        /// Gives its own buffers' room back.
        void letGo();

    private:
        /// Describes `input`'s two files into the scratch, each as a colour, their texels read and held where they are
        /// headers.
        void describe(const Input& input);

        /// Lets go of both files' texels a run described (`ChainPass::release`).
        void release();

        /// Whether the files described convert: a diffuse whose chain builds and a `_spec` read as a
        /// colour, each at a side a build lays (`ChainBuild::buildsAt`).
        bool converts() const;

        osg::ref_ptr<const osg::Image> mImage;
        osg::ref_ptr<const osg::Image> mPartner;
        std::optional<Resource::TexelsUnread> mUnread;

        std::optional<TextureData> mDiffuse;
        std::optional<TextureData> mSpecular;
        std::vector<MipLevel> mDiffuseLevels;
        std::vector<std::byte> mDiffuseTexels;
        std::vector<MipLevel> mSpecularLevels;
        std::vector<std::byte> mSpecularTexels;

        AlphaImage mGloss;
        std::vector<osg::Vec3f> mBand;
        std::vector<osg::Vec3f> mHighlights;

        /// The converted finest level, four bytes a texel, and the chain made of it.
        std::vector<std::byte> mConverted;
        std::vector<MipLevel> mConvertedLevel;
        ChainBuild& mChain;
        FileKeys& mKeys;
        TexelReads& mReads;
    };
}
