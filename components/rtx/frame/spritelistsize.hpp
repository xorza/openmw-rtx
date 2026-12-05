#pragma once

#include <cstdint>
#include <optional>

namespace Rtx
{
    /// How long one copy of the sprite tile list is, and how much of it a bin may fill, both off
    /// one high-water mark that grows and never shrinks. A frame the sizing misjudges is slow and
    /// not wrong: the tiles past the room fall back to `SPRITE_TILE_UNBINNED`, and the next frame
    /// is sized to what the device reported.
    class SpriteListSize
    {
    public:
        /// The most room the runs are ever given, so a report the device wrote cannot ask for an
        /// allocation no card has: sixty-four megabytes, room for four hundred thousand drops of
        /// rain over Balmora.
        static constexpr std::uint32_t sMostEntries = 16u << 20;

        /// What share of the frame's tiles a sprite is given room for before a bin has counted it: one tile in
        /// this many. A share and not a count, because a sprite's rectangle grows with the tile count.
        static constexpr std::uint32_t sUncountedShare = 64;

        /// What one bin into this copy came to.
        struct Report
        {
            /// The entries its runs needed, whether or not they fit.
            std::uint32_t mEntries = 0;

            /// How many sprites it had taken.
            std::uint32_t mSprites = 0;
        };

        /// Moves the mark for the frame about to be binned: `tiles` is what `Shaders::spriteTilesIn` says the
        /// camera covers, `sprites` how many the bin takes, and `reported` the last bin into this copy, where
        /// its report has been waited for.
        ///
        /// **Twice the last report to land, and the share of the tiles for every sprite that report did not
        /// count** (`docs/architecture.md`, "The sprite list has room for the sprites no report has counted"):
        /// a report lags the frames in flight, and a cell arrives with its emitters in one frame.
        void sizeFor(std::uint32_t tiles, std::uint32_t sprites, std::optional<Report> reported);

        /// What the pass is told it has room for after the starts.
        std::uint32_t getCapacity() const { return mCapacity; }

        /// Entries the buffer must hold: the starts and the capacity together.
        std::uint64_t getEntries() const { return std::uint64_t{ mTiles } + 1 + mCapacity; }

        /// What that comes to in bytes, which is what the buffer is grown to.
        std::uint64_t getBytes() const { return getEntries() * sizeof(std::uint32_t); }

    private:
        std::uint32_t mTiles = 0;
        std::uint32_t mCapacity = 0;

        /// The last report to land, and a bin of nothing before any has.
        Report mLanded;
    };
}
