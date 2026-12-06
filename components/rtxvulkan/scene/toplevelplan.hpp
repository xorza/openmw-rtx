#pragma once

#include <cstdint>
#include <optional>

#include <components/rtx/scene/sceneorigin.hpp>

namespace Rtx
{
    /// **Whether a placement leaves the top level as it stands, updates it or builds it whole**: the rule alone, over
    /// counts its owner keeps, with no structure and no device, so each case of it is a row of a test.
    ///
    /// A top level is recorded over the rows as they were last written, about an origin, with a count of how often
    /// a row changed anything but where its instance stands and of how many rows place one. It **stands** while no
    /// row was written since, nothing was refit and the frame is about the same origin. Recorded again, it is
    /// **updated** where only the instances' places moved, which keeps every instance and its place in the packing,
    /// and **built** whole where its shape did or the structure was made anew, which an update cannot start from.
    class TopLevelPlan
    {
    public:
        /// What a top level is recorded over.
        struct Recorded
        {
            /// The rows' writes so far (`SlotTable::getWrites`).
            std::uint64_t mWrites = 0;

            SceneOrigin mAbout;

            /// How many times a row changed anything but where its instance stands.
            std::uint64_t mShapes = 0;

            /// How many rows place an instance.
            std::uint32_t mPlaced = 0;
        };

        enum class Mode : std::uint8_t
        {
            Update,
            Build,
        };

        /// Whether nothing is to be recorded: the rows as they were recorded over, nothing refit, the same origin.
        /// **Whether the rows moved since the top level was last recorded, and not what a copy owes**: there is one
        /// top level, so a row the copy before was synced with is in it already. A refit alone still records, since
        /// a top level caches the bounds of what it names.
        bool stands(const std::uint64_t writes, const SceneOrigin& about, const bool refits) const
        {
            return !refits && mWrites == writes && mAbout == about;
        }

        /// How a top level of `shapes` and `placed` is recorded now.
        Mode modeFor(const std::uint64_t shapes, const std::uint32_t placed) const
        {
            return mShapes == shapes && mPlaced == placed ? Mode::Update : Mode::Build;
        }

        /// The top level was recorded over `over`.
        void recorded(const Recorded& over)
        {
            mWrites = over.mWrites;
            mAbout = over.mAbout;
            mShapes = over.mShapes;
            mPlaced = over.mPlaced;
        }

        /// **A structure built is a top level to record, whatever its rows say.** A top level holds each instance's
        /// bounds from the structure it named when it was recorded, and a slot built again may land its new
        /// structure at the address a buried one gave back: rows the same to the byte over different geometry.
        void structureBuilt() { mWrites.reset(); }

        /// The top level's own structure was made anew, which an update cannot start from: the next is a build.
        void madeAnew() { mShapes.reset(); }

    private:
        /// None before the first record, which an empty world asks for too.
        std::optional<std::uint64_t> mWrites;
        SceneOrigin mAbout;
        std::optional<std::uint64_t> mShapes;
        std::uint32_t mPlaced = 0;
    };
}
