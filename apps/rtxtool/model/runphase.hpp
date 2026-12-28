#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <variant>

namespace RtxTool
{
    /// No stop stands: the next to begin is `mNext`, once the run's stops are adopted and the world is played.
    struct AwaitingStop
    {
        std::size_t mNext = 0;

        /// Whether the stop before it measured its place, which a stop that goes on from it needs: nothing stands
        /// where one that failed or was passed over would have left the world.
        bool mAfterMeasured = false;

        bool operator==(const AwaitingStop&) const = default;
    };

    /// Stop `mStop` began and has not ended: arriving, warming up or measured, which its window says.
    struct Running
    {
        std::size_t mStop = 0;

        bool operator==(const Running&) const = default;
    };

    /// Stop `mStop` measured, and stands one frame more for its probe, traced with the sample `mSample`.
    struct Probing
    {
        std::size_t mStop = 0;
        std::uint32_t mSample = 0;

        bool operator==(const Probing&) const = default;
    };

    /// The run is over: its last stop ended, it had none, or it was abandoned.
    struct Done
    {
        bool operator==(const Done&) const = default;
    };

    using RunPhase = std::variant<AwaitingStop, Running, Probing, Done>;

    /// **Where a run stands among its stops, and the one writer of it.** A phase and not a handful of flags, so a
    /// probe's sample exists only while a probe is due and a stop's number only while one stands; each step is
    /// legal from the phases that have it alone, which an assert holds. It knows no world, no stop and no measurer:
    /// what a stop is and what ends it are its caller's.
    class RunSequence
    {
    public:
        const RunPhase& getPhase() const { return mPhase; }

        bool isDone() const { return std::holds_alternative<Done>(mPhase); }

        /// The stop that stands, running or held for its probe, or nothing between stops and after the last.
        std::optional<std::size_t> standing() const;

        /// The sample the probe due is traced with, or nothing where none is due.
        std::optional<std::uint32_t> probeSample() const;

        /// The stop the run is at, counted from nought: the one standing, else the next to begin, and the count
        /// of them once it is over or before they are known.
        std::size_t getAt() const;

        /// How many stops the run has, nought until they are adopted.
        std::size_t getCount() const { return mCount.value_or(0); }

        bool isAdopted() const { return mCount.has_value(); }

        /// `AwaitingStop::mAfterMeasured` of the stop about to begin; false while one stands and once the run is over.
        bool followsMeasured() const;

        /// The run's stops are known, `stops` of them: once, before the first begins. None ends the run.
        void adopted(std::size_t stops);

        /// The next stop was passed over before it began: the content has no such place.
        void passedOver();

        /// The next stop began.
        void began();

        /// The stop running measured its place. `probe` holds it one frame more, traced with that sample.
        void measured(std::optional<std::uint32_t> probe);

        /// The stop running failed, and the run goes on with the next: a run that a failure ends is `abandoned`.
        void failed();

        /// The probe's frame came back.
        void probed();

        /// The run ends where it stands.
        void abandoned() { mPhase = Done{}; }

    private:
        /// On to the stop after `stop`, which `measured` its place or did not, or done after the last.
        void advancePast(std::size_t stop, bool measured);

        RunPhase mPhase = AwaitingStop{};
        std::optional<std::size_t> mCount;
    };
}
