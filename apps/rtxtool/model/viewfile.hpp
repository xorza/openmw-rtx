#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <components/misc/result.hpp>

#include "benchrun.hpp"
#include "blockfile.hpp"

namespace RtxTool
{
    /// A list of places to profile, by view id and not by coordinates, so the frame a screenshot
    /// shows and the frame a number was measured on are the same frame.
    struct BenchSuite
    {
        std::string mName;
        std::string mNote{};

        /// In the order they were written, which is the order they are run in.
        std::vector<std::string> mViews{};

        /// Whether each hand-over waits for the distant ground it collects, or nothing to let the
        /// frame clock decide: `MWRender::RunSetup::mSettled`. A suite that times the streaming
        /// path says no, because waiting is most of what that path then measures — and a run
        /// under it may not be compared with a picture.
        std::optional<bool> mSettled{};

        /// How many cells out the world stands at every place of the suite, or nothing for the run's own:
        /// `[RTX] distant land cells`, which `--distant-cells` still names over it. What a suite measures the
        /// farthest reach a player can choose at says so here, because no place does.
        std::optional<float> mReach{};
    };

    /// The suites `file` holds. Throws when it is malformed, rather than quietly profiling somewhere else.
    std::vector<BenchSuite> readSuites(const BlockFile& file);

    /// The suite file at `path`, read whole (`readSuites`), which throws where it is missing as well.
    std::vector<BenchSuite> loadSuites(const std::filesystem::path& path);

    /// The suite called `name`, or null.
    const BenchSuite* findSuite(const std::vector<BenchSuite>& suites, std::string_view name);

    /// **One entry of a view file: a place, and the route it flies where it states one.** What a run does there, for
    /// how long and what it writes, is a stop's (`stopFor`), so a view carries none of it.
    struct View
    {
        Place mPlace{};

        /// Where the view flies to and how fast, where it names a `to` and a `speed`.
        std::optional<Route> mRoute{};

        /// `WhenAbsent::Skips` where the view came of "every view" (`chooseViews`).
        WhenAbsent mWhenAbsent = WhenAbsent::Fails;
    };

    /// A name as a stop's name, which a hash file's row and a file are keyed on: the name as it is, but each character
    /// a row or a file name cannot hold as `_`. A cell's `-2,-9` is `-2_-9`, which `slugOf`'s `2-9` would share with
    /// `2,9`.
    std::string stopNameOf(std::string_view name);

    /// One stop from a view file entry and the sky the command line named. A view id names one frame, so a place
    /// measured at dawn says so in `PlaceSky::mHour`; the command line still wins, as it does for `pos` and `look`, for
    /// the hour, the weather and the air, each where it names one. What comes back has the hour and the weather
    /// settled. The day is the line's, since a view names none, and is only for the moons; what the sky is turned
    /// through is not a condition of the place and stays the caller's.
    Stop stopFor(const View& view, const PlaceSky& given);

    /// The views `file` holds. Throws when it is malformed, rather than quietly rendering somewhere else.
    std::vector<View> readViews(const BlockFile& file);

    /// The view file at `path`, read whole (`readViews`), which throws where it is missing as well.
    std::vector<View> loadViews(const std::filesystem::path& path);

    /// The view called `name`, or null.
    const View* findView(const std::vector<View>& views, std::string_view name);

    /// Why no view is called `name`, in the one words every verb refuses an unknown view with.
    std::string describeUnknownView(std::string_view name);

    /// The views `named` asks for, in the order it names them; every one where it names "all", each of which the
    /// content may lack and the run not fail (`WhenAbsent::Skips`). Or why none can be chosen: a view that is not there
    /// or named twice, or a list that names none, which is the line's fault or a suite's, as the caller knows. One
    /// place, because `bench` reaches it through a suite and `shot` directly, and a run of one has to be reproducible
    /// with the other.
    Result<std::vector<View>, std::string> chooseViews(
        const std::vector<View>& views, const std::vector<std::string>& named);
}
