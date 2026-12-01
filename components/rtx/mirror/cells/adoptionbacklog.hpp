#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace Rtx
{
    /// **How many cells of its band the ring may lack by its own rule**, one cell adopted a frame: where more cells
    /// enter the band a frame than one, the far rim falls behind by the difference, which is the rule's and no
    /// fault. A band of reach `r` cells gains `2 (r + 1)` cells a cell flown, so the rule keeps up to
    /// `1 / (2 (r + 1))` cells a frame and no faster (`docs/research/2026-12-01-ring-adoption-at-speed.md`).
    /// Counted so a check tells that from a ring that idled or a reader that had no cell ready: the band lacking
    /// more than this is one of those two.
    ///
    /// **Counted from what the band lacks, net**: cells that entered on a walk where as many lacking ones left, an
    /// eye that turns round at speed, are not seen to enter, which leaves the backlog short and a check failing
    /// where the ring kept its rule, never passing where it did not.
    class AdoptionBacklog
    {
    public:
        /// A walk of `frame` begins, the band lacking `lacking` cells before the walk adopts. On a frame's first
        /// walk what the band gained since the last walk ended joins the backlog, which is never more than the band
        /// lacks, and the frame's one adoption leaves it; a frame walked again is the same frame.
        constexpr void open(const std::size_t frame, const std::uint32_t lacking)
        {
            if (mFrame == frame)
                return;
            mFrame = frame;

            const std::uint32_t entered = lacking > mLackedLast ? lacking - mLackedLast : 0;
            mCells = std::min(lacking, mCells + entered);
            mCells -= mCells > 0 ? 1 : 0;
        }

        /// A walk ended, the band lacking `lacking` cells.
        constexpr void close(const std::uint32_t lacking) { mLackedLast = lacking; }

        /// The most cells the band lacks where the ring adopted one on every frame it lacked any.
        constexpr std::uint32_t get() const { return mCells; }

    private:
        std::uint32_t mCells = 0;
        std::uint32_t mLackedLast = 0;

        /// The frame last opened, none before the first.
        std::optional<std::size_t> mFrame;
    };
}
