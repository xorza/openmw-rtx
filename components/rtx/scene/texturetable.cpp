#include "texturetable.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

#include <components/crashcatcher/crash.hpp>
#include <components/rtx/image/textureformat.hpp>

namespace Rtx
{
    bool TextureTable::hasRoom()
    {
        if (getLiveCount() < sCapacity)
            return true;

        if (releaseOldest())
            return true;

        // Counted and not reported: a table does not reach the scene's `Refusals`, and
        // `handScene` reports the limit on the hand-over that met it.
        ++mRefused;
        ++mRefusedArrivals;
        return false;
    }

    TextureIndex TextureTable::takeSlot(TextureRow row)
    {
        ++mRevision;

        // One size, so any freed slot will do — the row is written over wherever it sits, which
        // is what the arrivals list is for. The change list follows the rows in the same call,
        // because it is indexed by the slot.
        const TextureIndex index = takeRow(std::move(row));
        mChanges.grow(size());
        mChanges.note(index, SlotNews::Arrived);

        return index;
    }

    TextureIndex TextureTable::add(const VFS::Path::NormalizedView path, const osg::Image* const image,
        const TextureWrap wrap, const TextureEncoding encoding, const osg::Image* const partner)
    {
        assert((partner != nullptr) == (isConverted(encoding) && image != nullptr)
            && "a converted slot is two files, and no other slot is");
        const auto as = static_cast<std::size_t>(encoding);
        const auto at = static_cast<std::size_t>(wrap);

        if (const auto known = mPathIndex.find(path.value());
            known != mPathIndex.end() && known->second.mSlots[as][at] != sNoRow)
        {
            const TextureIndex standing = known->second.mSlots[as][at];
            if (rowAt(standing).mRest.mResting)
                wake(standing, image, partner);
            return standing;
        }

        if (!hasRoom())
            return sNoRow;

        // Found again, and after the room was made: it may have been made by freeing a slot that rested, the
        // path's own under another wrap or encoding among them, which takes the path's entry out of the lookup and
        // moves the others.
        auto held = mPathIndex.find(path.value());
        if (held == mPathIndex.end())
        {
            const PathChars::Kept kept = mPathChars.keep(path.value());
            PathHeld fresh{ .mSlots{}, .mChars = kept.mRun };
            for (auto& slots : fresh.mSlots)
                slots.fill(sNoRow);
            held = mPathIndex.try_emplace(kept.mPath, fresh).first;
        }

        const TextureFormat format = image != nullptr ? readFormat(*image, encoding) : TextureFormat::Unnamed;
        const TextureIndex index = takeSlot(TextureRow{
            .mSource = FileTexture{ .mPath = held->first, .mImage = image, .mPartner = partner, .mFormat = format },
            .mWrap = wrap,
            .mEncoding = encoding,
        });
        held->second.mSlots[as][at] = index;

        if (image != nullptr)
            mFormats.count(format, image->getNumMipmapLevels() > 1, image->getPixelFormat());

        return index;
    }

    TextureIndex TextureTable::take(const HoldTier tier, const VFS::Path::NormalizedView path, const osg::Image& image,
        const TextureWrap wrap, const TextureEncoding encoding, const osg::Image* const partner)
    {
        const TextureIndex slot = add(path, &image, wrap, encoding, partner);
        hold(slot, tier);
        return slot;
    }

    TextureIndex TextureTable::takeBaked(TextureRow row)
    {
        if (!hasRoom())
            return sNoRow;

        row.mWrap = TextureWrap::Clamp;
        return takeSlot(std::move(row));
    }

    TextureIndex TextureTable::addSpriteLight(const TextureIndex source)
    {
        assert(isLive(source) && "a bake of a slot nothing stands in");
        assert(std::holds_alternative<FileTexture>(rowAt(source).mSource) && "a bake of a bake");
        assert(rowAt(source).mEncoding == TextureEncoding::Colour && "a bake of a file that is no colour");
        assert(!rowAt(source).mRest.mResting && "a bake of a file nothing holds, which the room for it may free");

        const std::string_view path = std::get<FileTexture>(rowAt(source).mSource).mPath;
        if (const TextureIndex known = std::get<FileTexture>(rowAt(source).mSource).mSpriteLight; known != sNoRow)
            return known;

        const TextureIndex index = takeBaked(TextureRow{
            .mSource = SpriteLightTexture{ .mPath = path, .mBakedFrom = source },
            .mEncoding = TextureEncoding::Colour,
        });
        if (index == sNoRow)
            return sNoRow;

        // Read again, since a slot taken may have moved the rows. The bake is one more name on the path, whose
        // characters it reads once its source has gone.
        std::get<FileTexture>(rowAt(source).mSource).mSpriteLight = index;
        const auto held = mPathIndex.find(path);
        Crash::contract(held != mPathIndex.end(), "a file slot the path index does not know");
        ++held->second.mBakes;
        return index;
    }

    TextureIndex TextureTable::addGround(const MaterialIndex material, const GroundMap map)
    {
        assert(material != sNoRow && "a ground composite names its material");

        const auto side = static_cast<std::size_t>(map);
        if (mGroundIndex.holds(material) && mGroundIndex[material][side] != sNoRow)
            return mGroundIndex[material][side];

        const TextureIndex index = takeBaked(TextureRow{
            .mSource = GroundTexture{ .mGroundOf = material, .mMap = map },
            .mEncoding = map == GroundMap::Gloss ? TextureEncoding::Data : TextureEncoding::Colour,
        });
        if (index == sNoRow)
            return sNoRow;

        mGroundIndex.growTo(material, GroundSlots{ sNoRow, sNoRow });
        mGroundIndex[material][side] = index;
        return index;
    }

    void TextureTable::hold(const TextureIndex texture, const HoldTier tier)
    {
        if (texture.at() >= sCapacity)
            return;

        holdRow(texture, tier);
    }

    void TextureTable::drop(const TextureIndex texture, const HoldTier tier)
    {
        if (texture.at() >= sCapacity)
            return;

        if (!dropRow(texture, tier))
            return;

        // **A file the device stands rests, keeping its slot**, so residency may keep what stands and a take of it
        // finds it there; anything else goes now, a bake among it, since its source stands beside it.
        const TextureRow& row = rowAt(texture);
        if (std::holds_alternative<FileTexture>(row.mSource) && row.mStands)
            rest(texture);
        else
            release(texture);
    }

    void TextureTable::ask(const TextureIndex texture, const std::size_t level)
    {
        if (texture.at() >= sCapacity)
            return;

        assert(isLive(texture) && "an ask of a slot that stands no texture");
        TextureRow& row = rowAt(texture);
        row.mAsks.ask(level);
    }

    void TextureTable::unask(const TextureIndex texture, const std::size_t level)
    {
        if (texture.at() >= sCapacity)
            return;

        assert(isLive(texture) && "an ask taken back of a slot that stands no texture");
        TextureRow& row = rowAt(texture);
        row.mAsks.unask(level);
    }

    bool TextureTable::releaseOldest()
    {
        const TextureIndex oldest = oldestReleasable();
        if (oldest == sNoRow)
            return false;
        release(oldest);
        return true;
    }

    void TextureTable::rest(const TextureIndex slot)
    {
        auto* const file = std::get_if<FileTexture>(&rowAt(slot).mSource);
        assert(file != nullptr && "only a file rests");

        // The census counts what the host keeps, and the host keeps nothing of a slot that rests.
        if (file->mImage != nullptr)
            mFormats.discount(file->mFormat, file->mImage->getNumMipmapLevels() > 1);
        file->mImage = nullptr;
        file->mPartner = nullptr;
        file->mFormat = TextureFormat::Unnamed;

        restRow(slot);
        ++mRoomMade;
    }

    void TextureTable::wake(const TextureIndex slot, const osg::Image* const image, const osg::Image* const partner)
    {
        TextureRow& row = rowAt(slot);
        auto* const file = std::get_if<FileTexture>(&row.mSource);
        assert(file != nullptr && "only a file rests, and only one that rests wakes");
        wakeRow(slot);

        // The taker's images, which a rebuild describes the slot from; the device stands them already.
        file->mImage = image;
        file->mPartner = partner;
        file->mFormat = image != nullptr ? readFormat(*image, row.mEncoding) : TextureFormat::Unnamed;
        if (image != nullptr)
            mFormats.count(file->mFormat, image->getNumMipmapLevels() > 1, image->getPixelFormat());
    }

    void TextureTable::releasePath(const SteadyMap<std::string_view, PathHeld>::iterator held)
    {
        const Run chars = held->second.mChars;
        mPathIndex.erase(held);
        mPathChars.release(chars);
    }

    void TextureTable::release(const TextureIndex texture)
    {
        TextureRow& row = rowAt(texture);
        assert(row.mAsks.empty() && "a slot freed while something still reads it");
        if (row.mRest.mResting)
        {
            // Out of the rest first, which leaves the census as a slot that rests left it.
            wake(texture, nullptr, nullptr);
        }

        // The name leaves the lookup with the slot, or the next reference to it resolves to a slot
        // nothing is standing in.
        const auto named = [](const PathHeld& held) {
            return held.mBakes > 0 || std::ranges::any_of(held.mSlots, [](const auto& slots) {
                return std::ranges::any_of(slots, [](const TextureIndex slot) { return slot != sNoRow; });
            });
        };
        std::visit(
            [&]<class Source>(const Source& source) {
                if constexpr (std::is_same_v<Source, FileTexture>)
                {
                    const auto held = mPathIndex.find(source.mPath);
                    Crash::contract(held != mPathIndex.end(), "a file slot the path index does not know");
                    held->second.mSlots[static_cast<std::size_t>(row.mEncoding)][static_cast<std::size_t>(row.mWrap)]
                        = sNoRow;
                    if (source.mImage != nullptr)
                        mFormats.discount(source.mFormat, source.mImage->getNumMipmapLevels() > 1);
                    if (!named(held->second))
                        releasePath(held);
                }
                else if constexpr (std::is_same_v<Source, SpriteLightTexture>)
                {
                    // Its source no longer names it, where the source still stands and is the tenant it was baked
                    // from.
                    if (isLive(source.mBakedFrom))
                        if (auto* const file = std::get_if<FileTexture>(&rowAt(source.mBakedFrom).mSource);
                            file != nullptr && file->mSpriteLight == texture)
                            file->mSpriteLight = sNoRow;
                    const auto held = mPathIndex.find(source.mPath);
                    Crash::contract(held != mPathIndex.end(), "a bake of a path the path index does not know");
                    --held->second.mBakes;
                    if (!named(held->second))
                        releasePath(held);
                }
                else
                {
                    static_assert(std::is_same_v<Source, GroundTexture>);
                    const auto side = static_cast<std::size_t>(source.mMap);
                    Crash::contract(
                        mGroundIndex.holds(source.mGroundOf) && mGroundIndex[source.mGroundOf][side] == texture,
                        "a ground slot the ground index does not know");
                    mGroundIndex[source.mGroundOf][side] = sNoRow;
                }
            },
            row.mSource);

        row = TextureRow{};
        freeRow(texture);
        mChanges.note(texture, SlotNews::Freed);
        ++mRoomMade;
    }

    std::string_view pathOf(const TextureRow& row)
    {
        if (const auto* const file = std::get_if<FileTexture>(&row.mSource))
            return file->mPath;
        if (const SpriteLightTexture* const bake = std::get_if<SpriteLightTexture>(&row.mSource))
            return bake->mPath;
        return {};
    }

    const osg::Image* imageOf(const TextureRow& row)
    {
        const auto* const file = std::get_if<FileTexture>(&row.mSource);
        return file != nullptr ? file->mImage.get() : nullptr;
    }

    std::string nameOf(const TextureRow& row)
    {
        if (const auto* const file = std::get_if<FileTexture>(&row.mSource))
            return std::string(file->mPath);
        if (const SpriteLightTexture* const bake = std::get_if<SpriteLightTexture>(&row.mSource))
            return std::format("the light of {}", bake->mPath);
        const auto& ground = std::get<GroundTexture>(row.mSource);
        return std::format(
            "the ground{} of material {}", ground.mMap == GroundMap::Gloss ? " gloss" : "", ground.mGroundOf.at());
    }
}
