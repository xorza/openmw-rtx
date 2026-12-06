#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include <components/rtx/common/jobprogress.hpp>
#include <components/rtx/renderer/crossinghold.hpp>
#include <components/rtx/renderer/worldlack.hpp>

namespace MWRender
{
    /// **The rule of a wait for the world to stand whole**, with no device and no clock of its own: its caller
    /// covers a frame, hands what the frame left and the time, and is told what to do next. It counts what is left
    /// by `Rtx::WorldLack`'s one statement of whole, gives up once `patience` has passed with the count no lower,
    /// and keeps what a crossing's hold reports of itself.
    class StandWait
    {
    public:
        /// What a covered frame left to stand.
        struct Covered
        {
            /// Of the tier the change waits on. `mArriving` where the whole reach is waited for and the hand-over
            /// did more than place: the distant geometry arriving behind a wait for what is near extends every
            /// hand-over, which that wait asks nothing of.
            Rtx::WorldLack mLack;

            /// By the game's own near rule, the tier waited on or not: a tour's hold says beside its length how
            /// much of it a player's crossing has (`Rtx::CrossingHold::mNearMs`).
            Rtx::WorldLack mNearLack;
        };

        enum class Next : std::uint8_t
        {
            /// Nothing is left: the wait is over.
            Whole,

            /// The cover came nearer: cover again at once.
            CoverAgain,

            /// The cover came no nearer than the one before: wait for the reader's next cell before the next cover,
            /// since back to back the frame's thread spends a core beside the reader it waits for.
            AwaitCell,

            /// `patience` passed with what is left no lower: the world is shown as it stands.
            GaveUp,
        };

        explicit StandWait(std::chrono::steady_clock::duration patience);

        /// Takes the first cover, at `now`. Whether anything is left to wait for: a crossing whose band stands
        /// and a cut that stands at once wait for nothing and show no screen.
        [[nodiscard]] bool begin(const Covered& first, std::chrono::steady_clock::time_point now);

        /// Takes a cover after the first, at `now`.
        [[nodiscard]] Next covered(const Covered& after, std::chrono::steady_clock::time_point now);

        /// How far the wait has come, of what the first cover left: done once whole or given up.
        Rtx::JobProgress getProgress() const;

        /// What the wait held the game for, ended at `now`.
        Rtx::CrossingHold getHold(std::chrono::steady_clock::time_point now) const;

    private:
        /// What `lack` leaves to stand, nought where it is whole and one at the least where it is not: a hand-over
        /// still arriving with nothing counted is a thing left.
        static std::uint32_t leftOf(const Rtx::WorldLack& lack);

        std::chrono::steady_clock::duration mPatience;

        /// When the first cover returned, and when what is left last fell.
        std::chrono::steady_clock::time_point mBegan;
        std::chrono::steady_clock::time_point mNearer;

        /// What the first cover left, what the last did, and the least any has.
        std::uint32_t mCount = 0;
        std::uint32_t mLeft = 0;
        std::uint32_t mLeast = 0;

        std::uint32_t mCovers = 0;
        bool mGaveUp = false;

        /// How long into the hold the near rule first stood with the rest still to come, or nothing while it has
        /// not: nought where the first cover already stood by it.
        std::optional<double> mNearStoodMs;

        Rtx::WorldLack mLacked;
        Rtx::WorldLack mNearLacked;
    };
}
