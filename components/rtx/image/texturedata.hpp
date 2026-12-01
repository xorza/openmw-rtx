#pragma once

#include <algorithm>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

#include <components/rtx/common/index.hpp>

#include "textureencoding.hpp"
#include "textureformat.hpp"
#include "texturewrap.hpp"

namespace Rtx
{
    /// Where one mip level sits in a texture's bytes, and how big it is.
    struct MipLevel
    {
        std::uint32_t mOffset = 0;
        std::uint32_t mWidth = 0;
        std::uint32_t mHeight = 0;

        /// Where texel `x`, `y` of a loose level begins, at `bytes` a texel.
        constexpr std::size_t texelOffset(std::uint32_t x, std::uint32_t y, std::size_t bytes) const
        {
            return mOffset + (std::size_t{ y } * mWidth + x) * bytes;
        }

        /// Where the block at `column` and `band` of a block-compressed level begins, counted in
        /// blocks of four texels a side from the level's corner, at `bytes` a block.
        constexpr std::size_t blockOffset(std::uint32_t column, std::uint32_t band, std::size_t bytes) const
        {
            return mOffset + (std::size_t{ band } * ((mWidth + 3) / 4) + column) * bytes;
        }
    };

    /// **The most levels a chain holds**: a side of 32768 down to one texel, twice the longest side a device is asked
    /// to stand (`Shaders::TEXTURE_SIDE_MOST`), so a file of that side still stands from its second level. What every
    /// table indexed by a level is sized by; an image of a longer side is refused where it is described
    /// (`checkUploadable`).
    inline constexpr std::size_t sChainLevelsMost = 16;

    /// How many levels a chain from `width` by `height` down to one texel has: what
    /// `MipPyramid::layOutTo1x1` lays out, for an image made to hold one.
    inline std::uint32_t levelsTo1x1(std::uint32_t width, std::uint32_t height)
    {
        return static_cast<std::uint32_t>(std::bit_width(std::max(width, height)));
    }

    /// The shape of a chain of mip levels: where each one sits and how big it is. The shape and not
    /// the texels, because four payloads build the same chain.
    struct MipPyramid
    {
        std::vector<MipLevel> mLevels;

        void reuse() { mLevels.clear(); }

        bool isEmpty() const { return mLevels.empty(); }

        std::uint32_t getLevelCount() const { return static_cast<std::uint32_t>(mLevels.size()); }

        const MipLevel& getLevel(std::uint32_t level) const
        {
            assert(level < mLevels.size() && "a level past the end of the chain");
            return mLevels[level];
        }

        std::uint32_t getWidth() const { return mLevels.empty() ? 0 : mLevels.front().mWidth; }
        std::uint32_t getHeight() const { return mLevels.empty() ? 0 : mLevels.front().mHeight; }

        /// Where texel `(x, y)` of `level` begins, in a payload of `stride` bytes a texel.
        std::size_t offsetOf(std::uint32_t level, std::uint32_t x, std::uint32_t y, std::size_t stride) const
        {
            const MipLevel& which = getLevel(level);
            assert(x < which.mWidth && "a texel outside its level");
            assert(y < which.mHeight && "a texel outside its level");

            return which.texelOffset(x, y, stride);
        }

        /// Lays out a chain from `width` by `height` down to one texel, and answers how many bytes
        /// it needs laid as `laid` says. Every level's offset is in that payload.
        std::size_t layOutTo1x1(std::uint32_t width, std::uint32_t height, const TexelLayout& laid);

        /// Lays out one level per entry of `shape`, keeping their extents and renumbering their
        /// offsets into a payload laid as `laid` says, because the source's offsets are in the
        /// source's payload. Answers how many bytes that needs.
        std::size_t layOutLike(std::span<const MipLevel> shape, const TexelLayout& laid);
    };

    /// What stands in a texture slot, which decides what a description carries and how a backend builds it. Stated
    /// rather than deduced from sentinels, for the reason `Rtx::TextureKind` gives: a reader that works out which of
    /// four a value is works it out in its own order, and two orders are one rule written twice.
    enum class TextureSource : std::uint8_t
    {
        /// A file the content named, decoded. `TextureData::mBytes` and `mLevels` are the file's
        /// own, or the chain the host made of it (`MadeLayout`).
        File,

        /// The light bake of a sprite texture — `TextureKind::SpriteLight` says what a bake is —
        /// made on the device from that texture's alpha. `TextureData::mFrom` is the slot it is made
        /// from, and it carries no bytes: a bake is shaped like its source.
        SpriteBake,

        /// A chunk's layer stack, flattened on the device in the placement that writes the
        /// chunk's material row. `TextureData::mFrom` is that row, and it carries no bytes: a
        /// composite is `GROUND_COMPOSITE_EXTENT` square with a chain to one texel.
        GroundComposite,

        /// The same chunk's gloss, baked in the same pass from the same stack: how much of its
        /// ground reflects in red and how rough it is in green, as data. `TextureData::mFrom` is
        /// the chunk's row, and the image is shaped as its composite is.
        GroundGloss,

        /// What a slot is drawn as where what it names cannot stand: `describeStandIn`, whose
        /// bytes it carries. A backend stands one image for every such slot, and for a slot it has
        /// no room for, so a refusal costs the device nothing. Drawn only as a base colour: a reader
        /// of an optional map reads the slot as none, `TEXTURE_STANDS_IN`.
        StandIn,
    };

    /// What the textures a backend stands come to on the device, by what stands in each slot: which
    /// of them a memory budget is spent on. The stand-in costs a slot nothing and is not here.
    struct TextureSourceBytes
    {
        /// A file, with the chain it carried or the one the host made of it.
        std::uint64_t mFiles = 0;

        std::uint64_t mSpriteBakes = 0;

        /// The ground's composites and the canvas they are baked on, and their gloss.
        std::uint64_t mGroundComposites = 0;
        std::uint64_t mGroundGloss = 0;
    };

    /// A decoded texture, ready to upload and owning none of it. No graphics API in it, because an
    /// upload of a block-compressed file with its chain already built is a copy and never a
    /// conversion.
    struct TextureData
    {
        /// Which row of the backend's texture array this is, which is the slot a material holds.
        /// Carried rather than implied by position, because a slot a departing cell freed is taken
        /// over wherever it sits.
        TextureIndex mSlot = TextureIndex(0);

        /// How the slot is addressed past its edges, which is the sampler a backend binds it
        /// through. The scene's table says, per slot.
        TextureWrap mWrap = TextureWrap::Repeat;

        /// What stands in the slot, which says which of the fields below mean anything.
        TextureSource mSource = TextureSource::File;

        /// What the source names, by the source: the sprite texture a bake is made from, or the
        /// material row whose ground a composite or its gloss is. Nothing under `File` and
        /// `StandIn`, which are made from nothing but their own bytes.
        std::variant<std::monostate, TextureIndex, MaterialIndex> mFrom{};

        /// The slots a bake made on the device reads, which stand their own textures and never the stand-in when it is
        /// made (`CompositeQueue`): a ground composite's or its gloss's layers. Empty under every other source.
        std::span<const TextureIndex> mReads{};

        TextureFormat mFormat = TextureFormat::Bc1RgbaSrgb;

        /// What the slot's texels are, which the scene's table says per slot and `mFormat` follows.
        TextureEncoding mEncoding = TextureEncoding::Colour;

        std::uint32_t mWidth = 0;
        std::uint32_t mHeight = 0;

        /// The first level a file's readers want it from (`TextureTable::getWant`): what it stands whole from
        /// (`topLevel`). Nought for every other source, which stands from its finest.
        std::uint8_t mWant = 0;

        /// Every level, back to back, the levels indexing into it. Empty under `SpriteBake`,
        /// `GroundComposite` and `GroundGloss`, whose bytes are the device's.
        std::span<const std::byte> mBytes{};

        std::span<const MipLevel> mLevels{};

        /// What to call it in a capture — the file it came from. Spans storage the description's
        /// owner holds, like everything else here. Empty is allowed and only costs a nameless object
        /// in a debugger; every backend has somewhere to put it.
        std::string_view mName{};

        /// What stands beside it: a normal map file's spread, measured on the device as it arrives, and
        /// nothing beside any other. Derived, because the source and the encoding decide it.
        TextureCompanion getCompanion() const
        {
            return mSource == TextureSource::File && mEncoding == TextureEncoding::Normal ? TextureCompanion::Spread
                                                                                          : TextureCompanion::Neutral;
        }

        /// **Where the texture stands whole from**: the level its readers want (`mWant`), its last where they want
        /// past it, and never a level wider or taller than `side`; nothing where every level is larger than the side.
        /// The levels halve, so every level after it is within the side too (`docs/architecture.md`, "A texture stands
        /// from the level its nearest user asks").
        std::optional<std::uint32_t> topLevel(std::uint32_t side) const
        {
            for (std::uint32_t level = 0; level < mLevels.size(); ++level)
                if (std::max(mLevels[level].mWidth, mLevels[level].mHeight) <= side)
                    return std::max(
                        level, std::min<std::uint32_t>(mWant, static_cast<std::uint32_t>(mLevels.size() - 1)));

            return std::nullopt;
        }

        /// `level`'s own bytes, as its format lays it.
        std::span<const std::byte> bytesOf(std::uint32_t level) const
        {
            assert(level < mLevels.size() && "a level past the end of the chain");
            const MipLevel& at = mLevels[level];
            return mBytes.subspan(at.mOffset, layoutOf(mFormat).levelBytes(at.mWidth, at.mHeight));
        }

        /// How many bytes the levels from `level` on take as its format lays them: what an upload that
        /// begins there copies.
        std::size_t bytesFrom(std::uint32_t level) const;

        /// Whether every level lies inside the bytes it indexes at its format's layout: what
        /// `describeImage` guarantees and a reader of the bytes asserts rather than clamps, so a
        /// description short of its bytes fails where it is read and is not read as opaque or as
        /// nothing.
        bool levelsFit() const;
    };

}
