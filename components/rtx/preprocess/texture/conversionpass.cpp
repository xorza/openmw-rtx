#include "conversionpass.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

#include <components/misc/result.hpp>
#include <components/rtx/common/letgo.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/image/imagedescription.hpp>
#include <components/rtx/image/texels.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/shaders/brdf.h>
#include <components/rtx/shaders/look.h>

namespace Rtx
{
    namespace
    {
        /// Khronos' guard against a division by nought where the metalness is nought or one.
        constexpr float sEpsilon = 1e-6f;

        /// Khronos' perceived brightness: `sqrt(0.299 r² + 0.587 g² + 0.114 b²)`.
        float perceivedBrightness(const osg::Vec3f& colour)
        {
            return std::sqrt(
                0.299f * colour.x() * colour.x() + 0.587f * colour.y() * colour.y() + 0.114f * colour.z() * colour.z());
        }

        /// Khronos' `solveMetallic`: the root of the quadratic the brightness of the base colour that
        /// gives both the diffuse and the highlight solves to, nought under a dielectric's reflectance.
        float solveMetallic(float diffuse, float specular, float oneMinusSpecularStrength)
        {
            const float dielectric = Shaders::DIELECTRIC_F0;
            if (specular < dielectric)
                return 0.0f;
            const float a = dielectric;
            const float b = diffuse * oneMinusSpecularStrength / (1.0f - dielectric) + specular - 2.0f * dielectric;
            const float c = dielectric - specular;
            const float discriminant = std::max(b * b - 4.0f * a * c, 0.0f);
            return std::clamp((-b + std::sqrt(discriminant)) / (2.0f * a), 0.0f, 1.0f);
        }

        /// The nearest texel of a `width` by `height` level to the centre of texel `x`, `y` of one of
        /// `across` by `down`.
        std::uint32_t nearest(std::uint32_t at, std::uint32_t of, std::uint32_t extent)
        {
            return std::min(static_cast<std::uint32_t>((static_cast<double>(at) + 0.5) * extent / of), extent - 1);
        }

        /// `file` with its finest level alone, as a reader of nothing else takes it.
        TextureData finestOf(const TextureData& file)
        {
            TextureData finest = file;
            finest.mLevels = file.mLevels.first(1);
            finest.mBytes = file.mBytes.first(file.mLevels.front().mOffset + file.bytesOf(0).size());
            return finest;
        }
    }

    ConvertedTexel convertTexel(const osg::Vec3f& diffuse, const osg::Vec3f& specular)
    {
        const float dielectric = Shaders::DIELECTRIC_F0;
        const float oneMinusSpecularStrength = 1.0f - std::max({ specular.x(), specular.y(), specular.z() });
        const float metal
            = solveMetallic(perceivedBrightness(diffuse), perceivedBrightness(specular), oneMinusSpecularStrength);

        const osg::Vec3f fromDiffuse
            = diffuse * (oneMinusSpecularStrength / (1.0f - dielectric) / std::max(1.0f - metal, sEpsilon));
        const osg::Vec3f fromSpecular
            = (specular - osg::Vec3f(dielectric, dielectric, dielectric) * (1.0f - metal)) / std::max(metal, sEpsilon);
        const float blend = metal * metal;
        osg::Vec3f base = fromDiffuse * (1.0f - blend) + fromSpecular * blend;
        for (std::int32_t channel = 0; channel < 3; ++channel)
            base[channel] = std::clamp(base[channel], 0.0f, 1.0f);
        return ConvertedTexel{ .mBase = base, .mMetal = metal };
    }

    void ConversionPass::describe(const Input& input)
    {
        const Result<osg::ref_ptr<const osg::Image>, Resource::TexelsUnread> image
            = readTexels(input.mImage, input.mWhy, mReads);
        const Result<osg::ref_ptr<const osg::Image>, Resource::TexelsUnread> partner
            = readTexels(input.mPartner, input.mPartnerWhy, mReads);
        mUnread = !image.isOk() ? std::optional(image.error())
            : !partner.isOk()   ? std::optional(partner.error())
                                : std::nullopt;
        mDiffuse.reset();
        mSpecular.reset();
        if (mUnread.has_value())
        {
            mImage = nullptr;
            mPartner = nullptr;
            return;
        }
        mImage = image.value();
        mPartner = partner.value();

        const bool colour = input.mEncoding == TextureEncoding::ConvertedColour;
        const osg::Image& diffuse = colour ? *mImage : *mPartner;
        const osg::Image& specular = colour ? *mPartner : *mImage;

        mDiffuseLevels.clear();
        mDiffuseTexels.clear();
        const Result<TextureData, std::string> readDiffuse
            = describeImage(diffuse, TextureEncoding::Colour, mDiffuseLevels, mDiffuseTexels);
        mDiffuse = readDiffuse.isOk() ? std::optional(readDiffuse.value()) : std::nullopt;

        mSpecularLevels.clear();
        mSpecularTexels.clear();
        const Result<TextureData, std::string> readSpecular
            = describeImage(specular, TextureEncoding::Colour, mSpecularLevels, mSpecularTexels);
        mSpecular = readSpecular.isOk() ? std::optional(readSpecular.value()) : std::nullopt;
    }

    bool ConversionPass::converts() const
    {
        return mDiffuse.has_value() && mSpecular.has_value() && ChainBuild::rebuilds(*mDiffuse)
            && readsColour(*mSpecular)
            && ChainBuild::buildsAt(mSpecular->mLevels.front().mWidth, mSpecular->mLevels.front().mHeight);
    }

    void ConversionPass::digest(const Input& input, ContentStore::Digest& digest)
    {
        digest.add(input.mEncoding);
        digest.add(mKeys.of(input.mImage));
        digest.add(mKeys.of(input.mPartner));
    }

    void ConversionPass::run(const Input& input, Output& output)
    {
        describe(input);
        output.mForm = ChainForm::Stands;
        output.mBytes.clear();
        output.mUnread = mUnread;
        if (converts())
        {
            const TextureData& diffuse = *mDiffuse;
            const TextureData& specular = *mSpecular;
            const bool colour = input.mEncoding == TextureEncoding::ConvertedColour;

            // The diffuse's finest level, decoded. **One build for both chains**: the diffuse is read into the
            // converted level and whether it holds a cut before the build makes the converted chain over it.
            mChain.build(diffuse, 1);
            const bool cut = mChain.holdsCut(diffuse);
            const MipLevel paintedLevel = mChain.getLevel(0);
            const std::span<const std::byte> painted = mChain.getTexels(0);

            // The highlight, display-encoded as the artist saw it, and the exponent in its alpha.
            const MipLevel& shine = specular.mLevels.front();
            mGloss.build(finestOf(specular));
            mHighlights.clear();
            mHighlights.reserve(std::size_t{ shine.mWidth } * shine.mHeight);
            mHighlights.resize(std::size_t{ shine.mWidth } * shine.mHeight);
            mBand.reserve(std::size_t{ shine.mWidth } * 4);
            for (std::uint32_t row = 0; row < shine.mHeight; row += 4)
            {
                readTexelBand(specular, shine, row / 4, mBand);
                std::ranges::copy(mBand, mHighlights.begin() + std::ptrdiff_t{ row } * shine.mWidth);
            }

            // **Every texel of the slot's own file, with its partner's nearest.**
            const DisplayCurve& curve = DisplayCurve::get();
            const MipLevel& own = colour ? paintedLevel : shine;
            mConverted.reserve(std::size_t{ own.mWidth } * own.mHeight * 4);
            mConverted.assign(std::size_t{ own.mWidth } * own.mHeight * 4, std::byte{ 0 });
            for (std::uint32_t y = 0; y < own.mHeight; ++y)
                for (std::uint32_t x = 0; x < own.mWidth; ++x)
                {
                    const std::uint32_t dx = colour ? x : nearest(x, own.mWidth, paintedLevel.mWidth);
                    const std::uint32_t dy = colour ? y : nearest(y, own.mHeight, paintedLevel.mHeight);
                    const std::uint32_t sx = colour ? nearest(x, own.mWidth, shine.mWidth) : x;
                    const std::uint32_t sy = colour ? nearest(y, own.mHeight, shine.mHeight) : y;

                    const std::size_t from = (std::size_t{ dy } * paintedLevel.mWidth + dx) * 4;
                    osg::Vec3f light;
                    for (std::int32_t channel = 0; channel < 3; ++channel)
                        light[channel] = curve.toLinear(
                            std::to_integer<std::uint8_t>(painted[from + static_cast<std::size_t>(channel)]));
                    const osg::Vec3f highlight = toLinear(mHighlights[std::size_t{ sy } * shine.mWidth + sx]);
                    const ConvertedTexel converted = convertTexel(light, highlight);

                    const std::size_t into = (std::size_t{ y } * own.mWidth + x) * 4;
                    if (colour)
                    {
                        for (std::int32_t channel = 0; channel < 3; ++channel)
                            mConverted[into + static_cast<std::size_t>(channel)]
                                = curve.encodedByte(converted.mBase[channel]);
                        mConverted[into + 3] = painted[from + 3];
                    }
                    else
                    {
                        const auto exponent = static_cast<float>(mGloss.at(0, sx, sy));
                        mConverted[into + 0] = unitByte(converted.mMetal);
                        mConverted[into + 1] = unitByte(Shaders::roughnessOfExponent(exponent));
                        mConverted[into + 2] = std::byte{ 255 };
                        mConverted[into + 3] = std::byte{ 255 };
                    }
                }

            // The chain of the converted finest, to a texel, as a file of four loose bytes.
            mConvertedLevel.assign(1, MipLevel{ .mOffset = 0, .mWidth = own.mWidth, .mHeight = own.mHeight });
            const TextureData made{
                .mFormat = colour ? TextureFormat::Rgba8Srgb : TextureFormat::Rgba8Unorm,
                .mEncoding = colour ? TextureEncoding::Colour : TextureEncoding::Data,
                .mWidth = own.mWidth,
                .mHeight = own.mHeight,
                .mBytes = mConverted,
                .mLevels = mConvertedLevel,
            };
            mChain.build(made, levelsTo1x1(own.mWidth, own.mHeight));

            // A base colour in the diffuse's own block format where it has one and holds no cut; every other in
            // BC7.
            const bool blocked = layoutOf(diffuse.mFormat).isBlocked();
            output.mForm = colour && blocked && !cut ? ChainForm::Own : ChainForm::Bc7;
            // Room for the form's byte past the chain, as `ChainPass::run` keeps it.
            if (const std::optional<MadeLayout> laid = madeLayout(input, output.mForm))
                output.mBytes.reserve(laid->offsetOf(laid->mCount) + 1);
            if (output.mForm == ChainForm::Own)
            {
                TextureData asFile = made;
                asFile.mFormat = diffuse.mFormat;
                mChain.encode(asFile, 0, output.mBytes);
            }
            else
                mChain.encodeBc7(input.mEncoding, output.mBytes);
        }

        if (input.mRead != nullptr)
            *input.mRead = mImage;
        release();
    }

    std::optional<MadeLayout> ConversionPass::madeLayout(const Input& input, const ChainForm form)
    {
        const osg::Image& image = input.mImage;
        if (image.s() <= 0 || image.t() <= 0)
            return std::nullopt;

        const auto width = static_cast<std::uint32_t>(image.s());
        const auto height = static_cast<std::uint32_t>(image.t());
        MadeLayout laid{ .mWidth = width, .mHeight = height, .mCount = levelsTo1x1(width, height) };
        if (form == ChainForm::Bc7)
        {
            laid.mFormat = bc7FormatOf(input.mEncoding);
            return laid;
        }

        // A base colour in the diffuse's own block format, as `run` keeps it.
        const TextureFormat own = readFormat(image, input.mEncoding);
        if (form != ChainForm::Own || input.mEncoding != TextureEncoding::ConvertedColour || !layoutOf(own).isBlocked())
            return std::nullopt;
        laid.mFormat = own;
        return laid;
    }

    void ConversionPass::segmentEndsOf(const Input& input, const Output& output, std::vector<std::uint64_t>& ends)
    {
        segmentEndsOfLayout(madeLayout(input, output.mForm), output, ends);
    }

    bool ConversionPass::fits(const Input& input, const Output& output)
    {
        return fillsLayout(madeLayout(input, output.mForm), output.mForm, output.mBytes.size());
    }

    ChainScratch ConversionPass::scratchOf(const Input& input)
    {
        const bool colour = input.mEncoding == TextureEncoding::ConvertedColour;
        const osg::Image& diffuse = colour ? input.mImage : input.mPartner;
        const osg::Image& specular = colour ? input.mPartner : input.mImage;
        const TextureFormat diffuseFormat = readFormat(diffuse, TextureEncoding::Colour);

        ChainScratch scratch;
        scratch[ChainBuffer::DiffuseFile] = laidBytes(diffuse, diffuseFormat);
        scratch[ChainBuffer::SpecularFile] = laidBytes(specular, readFormat(specular, TextureEncoding::Colour));
        if (diffuse.s() <= 0 || diffuse.t() <= 0 || specular.s() <= 0 || specular.t() <= 0
            || (!isUploadable(diffuseFormat) && !isWidened(diffuseFormat)))
            return scratch;

        const auto diffuseWidth = static_cast<std::uint32_t>(diffuse.s());
        const auto diffuseHeight = static_cast<std::uint32_t>(diffuse.t());
        const auto shineWidth = static_cast<std::uint32_t>(specular.s());
        const auto shineHeight = static_cast<std::uint32_t>(specular.t());
        const std::size_t shineTexels = std::size_t{ shineWidth } * shineHeight;
        scratch[ChainBuffer::Gloss] = shineTexels;
        scratch[ChainBuffer::SpecularBand] = std::size_t{ shineWidth } * 4 * sizeof(osg::Vec3f);
        scratch[ChainBuffer::Highlights] = shineTexels * sizeof(osg::Vec3f);

        // The converted level is the slot's own file's finest, and its chain is built to a texel over the
        // diffuse's decoded finest: the build holds the larger of the two.
        const std::uint32_t ownWidth = colour ? diffuseWidth : shineWidth;
        const std::uint32_t ownHeight = colour ? diffuseHeight : shineHeight;
        const std::uint32_t levels = levelsTo1x1(ownWidth, ownHeight);
        scratch[ChainBuffer::Converted] = std::size_t{ ownWidth } * ownHeight * 4;
        ChainBuild::Scratch build = ChainBuild::scratchOf(diffuseWidth, diffuseHeight, TextureEncoding::Colour, 1);
        const ChainBuild::Scratch made = ChainBuild::scratchOf(ownWidth, ownHeight, input.mEncoding, levels);
        build.mAlpha = std::max(build.mAlpha, made.mAlpha);
        build.mTexels = std::max(build.mTexels, made.mTexels);
        build.mBand = std::max(build.mBand, made.mBand);
        build.mRing = std::max(build.mRing, made.mRing);
        scratch.setBuild(build);

        // Whole in BC7, or whole in the diffuse's block format, the larger.
        const TexelLayout bc7 = layoutOf(bc7FormatOf(input.mEncoding));
        const TexelLayout own = layoutOf(diffuseFormat);
        std::size_t asBc7 = 0;
        std::size_t asOwn = 0;
        for (std::uint32_t level = 0; level < levels; ++level)
        {
            const std::uint32_t across = std::max(ownWidth >> level, 1u);
            const std::uint32_t down = std::max(ownHeight >> level, 1u);
            asBc7 += bc7.levelBytes(across, down);
            asOwn += own.levelBytes(across, down);
        }
        scratch[ChainBuffer::Made] = std::max(asBc7, colour && own.isBlocked() ? asOwn : 0) + 1;
        return scratch;
    }

    ChainScratch ConversionPass::capacity() const
    {
        ChainScratch scratch;
        scratch[ChainBuffer::DiffuseFile] = mDiffuseTexels.capacity();
        scratch[ChainBuffer::SpecularFile] = mSpecularTexels.capacity();
        scratch[ChainBuffer::Gloss] = mGloss.capacity();
        scratch[ChainBuffer::SpecularBand] = mBand.capacity() * sizeof(osg::Vec3f);
        scratch[ChainBuffer::Highlights] = mHighlights.capacity() * sizeof(osg::Vec3f);
        scratch[ChainBuffer::Converted] = mConverted.capacity();
        return scratch;
    }

    void ConversionPass::letGo()
    {
        release();
        letGoOf(mDiffuseLevels);
        letGoOf(mDiffuseTexels);
        letGoOf(mSpecularLevels);
        letGoOf(mSpecularTexels);
        mGloss = AlphaImage();
        letGoOf(mBand);
        letGoOf(mHighlights);
        letGoOf(mConverted);
        letGoOf(mConvertedLevel);
    }

    void ConversionPass::release()
    {
        mImage = nullptr;
        mPartner = nullptr;
        mDiffuse.reset();
        mSpecular.reset();
    }
}
