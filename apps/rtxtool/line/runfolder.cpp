#include "runfolder.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <variant>
#include <vector>

#include <boost/program_options/variables_map.hpp>

#include <apps/rtxtool/instruments/numberof.hpp>
#include <apps/rtxtool/instruments/reportfile.hpp>
#include <components/common/language/result.hpp>
#include <components/crashcatcher/crash.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/configurationmanager.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/process.hpp>

namespace RtxTool {
namespace bpo = boost::program_options;

std::filesystem::path ownConfigDirectory(const Files::ConfigurationManager& config, const std::string_view run) {
    return config.getCachePath() / "rtxtool" / run;
}

std::string nameThisRun() {
    return std::format(
        "{}-{}", std::chrono::system_clock::now().time_since_epoch().count(), Platform::Process::currentId()
    );
}

std::optional<std::filesystem::path> findStoresFolder(
    const ContentCacheChoice& choice,
    const std::filesystem::path& cache
) {
    if (std::holds_alternative<NoContentCache>(choice)) {
        return std::nullopt;
    }
    if (const auto* const own = std::get_if<std::filesystem::path>(&choice)) {
        return *own;
    }
    return cache;
}

std::filesystem::path ownSavesFolder(const std::filesystem::path& own) {
    return own / "saves";
}

namespace {
/// Whether `entry` is the directory of a run still going: named `<time>-<process id>`, the whole of the
/// name, by a process that is running.
bool isLiveRun(const Disk::Entry& entry) {
    if (entry.mKind != Disk::Entry::Kind::Folder) {
        return false;
    }

    const std::string name = Files::pathToUnicodeString(entry.mPath.filename());
    const std::size_t dash = name.find('-');
    if (dash == std::string::npos) {
        return false;
    }

    const std::string_view spelled = name;
    const std::optional<std::uint64_t> started = numberOf<std::uint64_t>(spelled.substr(0, dash));
    const std::optional<std::uint32_t> process = numberOf<std::uint32_t>(spelled.substr(dash + 1));
    return started.has_value() && process.has_value() && Platform::Process::isRunning(*process);
}
} // namespace

void sweepAllButLiveRuns(Disk::FileSystem& disk, const std::filesystem::path& runs) {
    // A relative folder would be the working directory's, which under `omw` is the build's own harness folder.
    Crash::contract(runs.is_absolute(), "the runs' folder is not an absolute path");

    // Listed whole before anything goes, as `DriverCache::sweep` says why.
    const Result<std::vector<Disk::Entry>, std::error_code> listed = disk.list(runs);
    if (!listed.isOk()) {
        return;
    }

    // **The folder is the tool's own, and everything in it but a live run is left over**: a name the sweep
    // passed over stayed for good, as the runs a build named in hex did, and the files of the layout before
    // runs had folders of their own.
    for (const Disk::Entry& entry : listed.value()) {
        if (!isLiveRun(entry)) {
            std::ignore = disk.removeTree(entry.mPath);
        }
    }
}

void adoptConfigDirectory(
    Disk::FileSystem& disk,
    bpo::variables_map& variables,
    const std::filesystem::path& directory
) {
    requireFolder(disk, directory);

    // The map's own entry and not a second parse: `config` is a composing option, so a value stored from a
    // second source would be merged by rules that are Boost's to keep, and `readConfiguration` reads the
    // container as it finds it. Present whenever the line was parsed against
    // `ConfigurationManager::addCommonOptions`, because `store` writes a defaulted value for every option of
    // its description.
    const auto found = variables.find("config");
    Crash::contract(found != variables.end(), "the variables were not parsed against the engine's common options");

    found->second.as<Files::MaybeQuotedPathContainer>().push_back(Files::MaybeQuotedPath{ directory });
}
} // namespace RtxTool
