#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

#include <components/rtx/common/slotledger.hpp>

namespace Rtx
{
    class PlanCounts;
    class ResidencyDevice;

    /// **Which blocks the arena asks and gives back at a frame's close, and what a refusal holds the plan to**
    /// (`docs/architecture.md`, "Content's memory"). A block the device refuses is the device stating its room: the
    /// plan is held to what the arena held then, and the device is asked again after a wait that doubles, one block a
    /// wait, where a refused block was asked again at every close beside a plan that lowered nothing.
    class ArenaBlocks
    {
    public:
        /// The longest a refusal waits before the device is asked again, in frames closed.
        static constexpr std::uint32_t sAskAgainMost = 256;

        /// What a frame's close is of.
        struct Closing
        {
            ResidencyDevice& mDevice;
            SlotLedger& mLedger;
            const PlanCounts& mCounts;

            /// The cap the frame's plan ran under (`capUnder`).
            std::uint64_t mCapBytes = 0;
        };

        /// The cap the plan runs under: the device's, held to what the arena held at a refusal while its wait lasts.
        std::uint64_t capUnder(std::uint64_t deviceCapBytes) const;

        /// An operation found no room in the arena at `place` (`SlotLayout::placeOf`), nothing could drain to make
        /// it and the arena holds every chunk the plan stands in: the transit chunk is asked at the close, where a
        /// lowering's destination stands while its source retires.
        void wantTransit(std::size_t place) { mTransitWanted[place] = true; }

        /// The device refused a block this frame, the arena holding `heldBytes`: a wait of one frame, or of twice the
        /// last, `sAskAgainMost` at the most, where a refusal stood already.
        void refused(std::uint64_t heldBytes);

        /// A block arrived this frame and none was refused: the device has room, and no refusal stands.
        void arrived() { mRefusal.reset(); }

        /// Asks the blocks the plan stands in and the arena lacks, and gives back the free ones past the cap; under a
        /// refusal, counts a frame off its wait and asks none, then one once the wait is over.
        void close(const Closing& closing);

    private:
        /// A refusal that stands: what the arena held, how long this wait is and what is left of it, and whether the
        /// one block asked after it is yet to be answered.
        struct Refusal
        {
            std::uint64_t mHeldBytes = 0;
            std::uint32_t mPeriod = 1;
            std::uint32_t mFramesLeft = 1;
            bool mAsked = false;
        };

        std::optional<Refusal> mRefusal;
        std::array<bool, sSlotKindCount> mTransitWanted{};
    };
}
