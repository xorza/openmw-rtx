#pragma once

#include <cstdint>
#include <variant>

namespace RtxTool
{
    /// How much of a run a number asks for: a count of frames, seconds of the world, or until a window is closed.
    /// **One of the three and never two**, so no reader decides which wins; made by the three named ways below, and
    /// asking for nothing where none was used.
    class BenchSpan
    {
    public:
        /// The count a span until closed comes to (`getFrames`). **A count and not a special case to the
        /// schedule**, so one serves eight frames and a session flown for an hour; what makes room for a run's
        /// frames asks `isUntilClosed` instead, since room for this many is thirty gigabytes a row.
        static constexpr std::uint32_t sUntilClosed = ~0u;

        /// A span that asks for nothing.
        BenchSpan()
            : mAsked(Frames{ 0 })
        {
        }

        static BenchSpan frames(const std::uint32_t count) { return BenchSpan(Frames{ count }); }
        static BenchSpan seconds(const float seconds) { return BenchSpan(Seconds{ seconds }); }
        static BenchSpan untilClosed() { return BenchSpan(UntilClosed{}); }

        bool empty() const;
        bool isUntilClosed() const { return std::holds_alternative<UntilClosed>(mAsked); }

        /// How many frames this comes to at `step` seconds a frame, the run's own
        /// (`worldStep`). At least one for a span that asked for anything at all, and
        /// nought for one that asked for nothing. Throws `std::range_error` for seconds that come to
        /// `sUntilClosed` or more.
        std::uint32_t getFrames(float step) const;

        bool operator==(const BenchSpan&) const = default;

    private:
        struct Frames
        {
            std::uint32_t mCount;
            bool operator==(const Frames&) const = default;
        };

        struct Seconds
        {
            float mSeconds;
            bool operator==(const Seconds&) const = default;
        };

        struct UntilClosed
        {
            bool operator==(const UntilClosed&) const = default;
        };

        using Asked = std::variant<Frames, Seconds, UntilClosed>;

        explicit BenchSpan(const Asked asked)
            : mAsked(asked)
        {
        }

        Asked mAsked;
    };

    /// How long a stop runs and how much of it is thrown away first. Filled from the command line
    /// by the harness; a route's speed is the route's own (`Route::mSpeed`).
    struct BenchSpec
    {
        BenchSpan mRun;
        BenchSpan mWarm;

        std::uint32_t getMeasured(float step) const { return mRun.getFrames(step); }
        std::uint32_t getWarmup(float step) const { return mWarm.getFrames(step); }
    };
}
