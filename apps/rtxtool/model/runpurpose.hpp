#pragma once

#include <filesystem>
#include <variant>

namespace RtxTool
{
    /// The files a flown run writes, each empty where the line asked for none. What `RunRecord::begin` removes of an
    /// earlier run is exactly these and each stop's own.
    struct RecordFiles
    {
        /// The run as a record.
        std::filesystem::path mJson;

        /// The hashes of the frames it drew.
        std::filesystem::path mHashes;
    };

    /// A run that flies its stops and answers for them.
    struct Flies
    {
        RecordFiles mFiles;

        /// Whether the run ends the session when its last stop does. False is a window somebody keeps flying after
        /// the schedule has run out.
        bool mQuitAtEnd = true;
    };

    /// A run that stands the world only to say what it would fly (`tour --plan`). It owns no file, so it removes
    /// none and owes none, and nothing measured is what it was asked and no failure.
    struct PlansOnly
    {
    };

    using RunPurpose = std::variant<Flies, PlansOnly>;

    /// The files a run of `purpose` writes, or null for one that writes none.
    inline const RecordFiles* filesOf(const RunPurpose& purpose)
    {
        const Flies* const flies = std::get_if<Flies>(&purpose);
        return flies != nullptr ? &flies->mFiles : nullptr;
    }

    /// Whether a run of `purpose` ends the session by itself: a plan once it is printed, a flight where it says so.
    inline bool quitsAtEnd(const RunPurpose& purpose)
    {
        const Flies* const flies = std::get_if<Flies>(&purpose);
        return flies == nullptr || flies->mQuitAtEnd;
    }
}
