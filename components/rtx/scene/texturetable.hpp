#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <osg/Image>
#include <osg/ref_ptr>

#include <components/rtx/common/index.hpp>
#include <components/rtx/containers/rowvector.hpp>
#include <components/rtx/containers/slots.hpp>
#include <components/rtx/containers/steadymap.hpp>
#include <components/rtx/image/formatcensus.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/textureformat.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/vfs/pathutil.hpp>

#include "pathchars.hpp"
#include "residentrows.hpp"
#include "sceneroom.hpp"
#include "textureasks.hpp"

namespace Rtx
{
    /// A file the content named.
    struct FileTexture
    {
        /// Its path, in the table's own characters (`PathChars`), which stand while a slot or a bake of the file
        /// does.
        std::string_view mPath;

        /// The file's image, which the upload reads: the one the adder held, so the frame that
        /// uploads it opens nothing. Null for a file nothing reads at, and while the slot rests.
        osg::ref_ptr<const osg::Image> mImage{};

        /// A converted slot's other file (`isConverted`): its `_spec` beside a base colour, its diffuse
        /// beside a metal-roughness map. Null for every other slot.
        osg::ref_ptr<const osg::Image> mPartner{};

        /// `mImage`'s format as the row's encoding reads it, read when the image is taken.
        /// `TextureFormat::Unnamed` where there is no image.
        TextureFormat mFormat = TextureFormat::Unnamed;

        /// The light bake made of the slot (`TextureTable::addSpriteLight`), or `sNoRow`.
        TextureIndex mSpriteLight = sNoRow;
    };

    /// What a sprite's own texture leaves of the light crossing it, baked from its alpha:
    /// six-way lighting, because a billboard has no thickness and its alpha is the only record
    /// of where the thick parts are. For every texel and each of the four in-plane directions,
    /// how much light from that side reaches it through the texels between; the two
    /// out-of-plane directions are the alpha itself, so the shader derives them. A texel of
    /// alpha `a` seen through one sprite width has transmittance `1 - a`, so every texel a
    /// sideways ray passes multiplies by `(1 - a) ^ (1 / N)` for a level `N` texels across.
    /// Baked per level from that level's own alpha, because the shader samples both at one
    /// level. The channels are light from `+u`, `-u`, `+v`, `-v` in the texture's own
    /// coordinates, as `sprites.glsl` reads.
    ///
    /// Made on the device as the sprite arrives, `spritelight.comp`, and held by a test to the
    /// host's statement of it, `Testing::SpriteLightBake`.
    struct SpriteLightTexture
    {
        /// The path of the file it is baked from, which the bake keeps standing in the table's characters: what
        /// names it once its source went.
        std::string_view mPath;

        /// The file slot it is baked from, the one its sprite reads. A slot and not the file's name, since a file
        /// stands in a slot a wrap, and the one found by name was whichever came first, held by whoever else wore
        /// the file.
        TextureIndex mBakedFrom = sNoRow;
    };

    /// Which of a chunk's two flattened maps a ground slot is.
    enum class GroundMap : std::uint8_t
    {
        Albedo,
        Gloss,
    };

    inline constexpr std::size_t sGroundMapCount = 2;

    /// A chunk's ground, flattened from its layer stack.
    struct GroundTexture
    {
        /// The material the composite flattens, so a slot says whose ground it is however long ago it was made.
        MaterialIndex mGroundOf = sNoRow;

        GroundMap mMap = GroundMap::Albedo;
    };

    /// One slot of the table: what stands in it, and how it is addressed past its edges. **What it is made from is
    /// one of three, each with its own facts and no other's**, and a live slot never becomes another; a free row's
    /// source means nothing, as whether a slot is live is the table's to say (`HeldRows::isLive`).
    struct TextureRow
    {
        std::variant<FileTexture, SpriteLightTexture, GroundTexture> mSource;

        TextureWrap mWrap = TextureWrap::Repeat;

        /// What the slot is read as: a file's as it was taken, a bake's as its source makes it.
        TextureEncoding mEncoding = TextureEncoding::Colour;

        /// Whether the device stands something of it, as residency last said (`TextureTable::setStanding`): what lets a
        /// file rest once nothing names it, its device image kept for the next take.
        bool mStands = false;

        /// Its place among the slots that rest (`TextureTable::drop`, `RestQueue`): the order a full table frees them
        /// in.
        RestPlace<TextureIndex> mRest{};

        /// The levels it is asked at (`TextureTable::getWant`): one ask for each material that reads it, at the level
        /// the finest footprint asked of the material makes of it, and one at level 0 for each holder that reads it
        /// itself. Empty where nothing reads it.
        TextureAsks mAsks{};
    };

    /// The path of the file `row` holds or is baked from; empty for a ground.
    std::string_view pathOf(const TextureRow& row);

    /// The image a file's slot holds for its upload; null for every other slot, and for a file with none.
    const osg::Image* imageOf(const TextureRow& row);

    /// What a person reads `row` as, in a refusal or a legend: a file's path, and what a bake or a composite was
    /// made from.
    std::string nameOf(const TextureRow& row);

    /// Every texture the scene names, what still names each one, and which slots changed. A slot
    /// is live from its take, before anything names it, and reference counted from the hold that
    /// follows. Two ways in and one table: a slot is a file the content named or a key this renderer
    /// made for something it baked, never both. A slot that is freed keeps its index.
    ///
    /// **A file residency stands rests when nothing names it** (`docs/architecture.md`, "One residency policy for the
    /// content"): it keeps its slot, its path and the device's image, and lets go of the host's, so the next take of it
    /// is the slot it had, with nothing described and nothing uploaded. It is freed once residency stops standing it
    /// (`SceneDesc::standTexture`), and the oldest first where the array is full or more rest than are held
    /// (`SceneDesc::boundResting`).
    /// A bake is freed the moment nothing names it, since its source stands beside it.
    ///
    /// **A slot is a file, its wrap and its encoding.** The same file bound clamped and bound
    /// repeating is two slots, because the wrap is the sampler's and a sampler is per slot; the
    /// same file bound as a colour and as data is two, because the encoding is the image's format.
    /// A file names up to twelve, one per `TextureWrap` and `TextureEncoding`.
    class TextureTable : public ResidentRows<TextureRow, TextureIndex>
    {
    public:
        /// How many slots stand at once: the bindless array's, less the one its neutral texel
        /// takes. A world past it is content this renderer draws neutral, and never a frame that
        /// stops: an arrival that would take one more slot is refused and counted.
        static constexpr std::size_t sCapacity = Shaders::TEXTURE_NEUTRAL;

        /// Holds the rows, the lookup by path and the arrivals at `room`, so no arrival up to it
        /// moves them.
        void reserve(const SceneRoom& room)
        {
            reserveRows(room.mTextures);
            mChanges.reserve(room.mTextures);
            mPathIndex.reserve(room.mTextures);
            mPathChars.reserve(std::size_t{ room.mTextures } * sPathCharsRoom);
            mGroundIndex.reserve(room.mMaterials);
        }

        /// The slot for `path` under `wrap` and `encoding`, taking one where this has not met the
        /// three. Live from here, before anything names it, and until the last thing that named it
        /// lets go. `sNoRow` where they are new and `sCapacity` slots already stand.
        ///
        /// @param image what the upload reads for the slot: kept by the add that takes it, and
        ///        counted in `getFormats` while the slot stands. Null where nothing reads at `path`,
        ///        which the upload stands in for and refuses.
        /// @param partner a converted slot's other file, `FileTexture::mPartner`, whose path `path`
        ///        names beside `image`'s.
        TextureIndex add(VFS::Path::NormalizedView path, const osg::Image* image,
            TextureWrap wrap = TextureWrap::Repeat, TextureEncoding encoding = TextureEncoding::Colour,
            const osg::Image* partner = nullptr);

        /// The same with no image, for a caller that describes its textures to the backend itself,
        /// as a test does.
        TextureIndex add(VFS::Path::NormalizedView path, TextureWrap wrap = TextureWrap::Repeat,
            TextureEncoding encoding = TextureEncoding::Colour)
        {
            return add(path, nullptr, wrap, encoding);
        }

        /// The slot for the light bake of the sprite texture standing in `source`, a live file's slot read as a
        /// colour, taking one where `source` has none. The same slots and the same reference counting as a file's.
        /// Clamped, because a bake is one image whose coordinates run edge to edge. `sNoRow` as `add` answers it.
        TextureIndex addSpriteLight(TextureIndex source);

        /// The slot for the ground `map` of the chunk `material` flattens, taking one where
        /// the material has none: the albedo as a colour, the gloss as data. One material is one
        /// chunk, and one that takes the material over is a different chunk that wants the slot
        /// overwritten. Clamped and refused as `addSpriteLight` is.
        TextureIndex addGround(MaterialIndex material, GroundMap map);

        /// **The first level `slot` is wanted from**, the finest its readers ask (`TextureRow::mAsks`), and nothing
        /// where nothing asks: no distance is known for it, which is not a want of level 0, though a texture demanded
        /// so stands whole (`ResidencyPlan`; `docs/architecture.md`, "A texture stands from the level its nearest user
        /// asks").
        std::optional<std::uint8_t> getWant(const TextureIndex slot) const { return rowAt(slot).mAsks.finest(); }

        std::span<const TextureIndex> getArrived() const { return mChanges.getArrived(); }
        std::span<const TextureIndex> getFreed() const { return mChanges.getFreed(); }

        /// How many slots this has ever taken, which is the share of the scene's structure revision
        /// that textures decide. A revision and not a count, because a slot freed and taken again
        /// has to read as a change.
        std::uint64_t getRevision() const { return mRevision; }

        /// How many times this has ever made room for a take, which is what a refused take waits on (`RefusedTakes`):
        /// a slot freed, or a file come to rest, which frees no slot and which `hasRoom` frees for the next take of
        /// another.
        std::uint64_t getRoomMade() const { return mRoomMade; }

        /// Settles what a drop took out of the arrivals, so they can be read, and files the slots that came to rest
        /// since the last.
        void compact()
        {
            mChanges.compact();
            settleResting();
        }

        void clearArrivals()
        {
            mChanges.clearArrivals();
            mRefusedArrivals = 0;
        }

        // `getRefused` is read by the tests and by nothing else.
        /// How many new textures were refused because `sCapacity` slots stood, ever, and since the
        /// last `clearArrivals`: drawn neutral, and reported by `handScene` on the hand-over
        /// that met the limit.
        std::uint32_t getRefused() const { return mRefused; }
        std::uint32_t getRefusedArrivals() const { return mRefusedArrivals; }

        /// The formats of the images the standing slots keep, one count a slot.
        const FormatCensus& getFormats() const { return mFormats; }

    private:
        /// What holds and takes a slot: the scene, whose `Hold` is the one way a holder outside
        /// the tables names one, and the material table, which holds what a material names.
        friend class SceneDesc;
        friend class MaterialTable;

        /// The slot `image`, read from `path`, stands in under `wrap` and `encoding`, held for the
        /// caller until it drops it: what a surface, a sprite, a sky layer and a moon turn their
        /// image into. `sNoRow`, holding nothing, where `add` refuses it.
        TextureIndex take(HoldTier tier, VFS::Path::NormalizedView path, const osg::Image& image,
            TextureWrap wrap = TextureWrap::Repeat, TextureEncoding encoding = TextureEncoding::Colour,
            const osg::Image* partner = nullptr);

        /// Takes and gives back one name on a slot. A slot this never hands out — `sNoRow`, and
        /// the neutral texel a layer names where the table had no room — is "none" and costs a
        /// compare. The slot is freed by the `drop` after which nothing names it. A particle
        /// emitter's sprite names a texture this way: an emitter is rebuilt every frame, so whatever
        /// recognises it between frames is what has to hold the texture.
        void hold(TextureIndex texture, HoldTier tier);
        void drop(TextureIndex texture, HoldTier tier);

        /// One ask more, and one fewer, of `texture` at `level`: what a material that reads it says of it, and a
        /// holder that reads it itself (`SceneDesc::takeReading`). Nothing for "none", as `hold` takes none.
        void ask(TextureIndex texture, std::size_t level);
        void unask(TextureIndex texture, std::size_t level);

        /// Whether a new slot may be taken, freeing the oldest to rest where the array is full, and
        /// counting and reporting the refusal where none rests.
        bool hasRoom();

        /// Lays `slot`, a file nothing names, to rest, letting go of its host images.
        void rest(TextureIndex slot);

        /// Takes `slot` back from its rest for a take of it, with the images the taker holds.
        void wake(TextureIndex slot, const osg::Image* image, const osg::Image* partner);

        /// Takes `slot` out of the lookups and the census, empties it and reports it freed.
        void release(TextureIndex texture);

        /// Frees the slot that has rested longest of those no bake is made from, where the table is full or past its
        /// bound (`SceneDesc::boundResting`), and answers whether there was one. **A file a sprite's light bake is made
        /// from stays while the bake does** (`FileTexture::mSpriteLight`): residency shapes the bake from its source's
        /// slot, and a bake whose source went is refused for good.
        bool releaseOldest();

        /// The slot `releaseOldest` would free, or `sNoRow`.
        TextureIndex oldestReleasable()
        {
            return oldestResting([](const TextureRow& row) {
                const FileTexture* const file = std::get_if<FileTexture>(&row.mSource);
                return file != nullptr && file->mSpriteLight == sNoRow;
            });
        }

        /// Puts `row` in a free slot where there is one, in a new one otherwise, and counts the
        /// arrival.
        TextureIndex takeSlot(TextureRow row);

        /// The slot a file holds under each encoding and wrap, `sNoRow` where it holds none.
        using FileSlots = std::array<std::array<TextureIndex, sTextureWrapCount>, sTextureEncodingCount>;

        SlotChanges<TextureIndex> mChanges;

        /// A material's ground slots, one a `GroundMap`, `sNoRow` where it holds none.
        using GroundSlots = std::array<TextureIndex, sGroundMapCount>;

        /// What stands of one path: its slots, its characters, and how many bakes of it stand. The entry and its
        /// characters go once no slot and no bake names them.
        struct PathHeld
        {
            FileSlots mSlots;
            Run mChars;
            std::uint32_t mBakes = 0;
        };

        /// Lets go of `held`, a path's entry no slot and no bake names any more, with its characters.
        void releasePath(SteadyMap<std::string_view, PathHeld>::iterator held);

        /// The characters a table made with its room holds a texture: content's paths run to some forty.
        static constexpr std::size_t sPathCharsRoom = 64;

        /// Takes a slot for a bake, clamped, or `sNoRow` where the table has no room.
        TextureIndex takeBaked(TextureRow row);

        /// The lookups, so that naming a texture again is the slot it already has, where a scan was
        /// O(materials x textures): a cell is a hundred of each and paid it on every material it
        /// resolved. A path's entry leaves its map when its last slot is freed. **No node an entry**: a table a
        /// world fills and empties cell by cell is a steady map, and a ground's slots are a row its material indexes,
        /// where each file met and each chunk flattened was a node taken from the heap on the frame it arrived.
        /// **A path is kept once**, in `mPathChars`: the lookup's key and the rows' views are the one copy.
        PathChars mPathChars;
        SteadyMap<std::string_view, PathHeld> mPathIndex;
        RowVector<GroundSlots, MaterialIndex> mGroundIndex;

        std::uint64_t mRevision = 0;
        std::uint64_t mRoomMade = 0;
        std::uint32_t mRefused = 0;
        std::uint32_t mRefusedArrivals = 0;
        FormatCensus mFormats;
    };

    /// Which takes of one image the table refused, a bit a take, an encoding and a wrap each, and how much room the
    /// table had made then (`TextureTable::getRoomMade`). A refused take is asked again once that count moves, because
    /// nothing else makes room, and not before, because until then asking is a path built to be refused. The one rule
    /// for every resolver that takes a texture.
    class RefusedTakes
    {
    public:
        /// Whether take `bit` was refused and the table has made no room since.
        bool stands(std::uint32_t bit, std::uint64_t room) const { return mAt == room && (mBits & bit) != 0; }

        void refuse(std::uint32_t bit, std::uint64_t room)
        {
            if (mAt != room)
                mBits = 0;

            mBits |= bit;
            mAt = room;
        }

    private:
        std::uint32_t mBits = 0;
        std::uint64_t mAt = 0;

        static_assert(sTextureEncodingCount * sTextureWrapCount <= 32, "a take of every encoding and wrap a bit");
    };
}
