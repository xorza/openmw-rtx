#include "consolehistory.hpp"

#include <sstream>
#include <utility>

#include <components/common/language/result.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>

namespace MWGui {
ConsoleHistory openConsoleHistory(Disk::FileSystem& disk, const std::filesystem::path& file, const std::size_t most) {
    Result<std::string, Platform::IoError> text = disk.readText(file);
    if (!text.isOk() && text.error().mFailure != Platform::IoFailure::NotFound) {
        Log(Debug::Error) << "Failed to read the console's history in " << file
                          << ", so it is not written: " << text.error().mCode.message();
        return {};
    }

    ConsoleHistory history;
    std::istringstream lines(text.isOk() ? std::move(text.value()) : std::string());
    for (std::string line; std::getline(lines, line);) {
        history.mCommands.push_back(line);
        if (history.mCommands.size() > most) {
            history.mCommands.pop_front();
        }
    }

    std::string kept;
    for (const std::string& command : history.mCommands) {
        kept += command;
        kept += '\n';
    }
    if (const Result<void, Platform::IoError> written = disk.writeWhole(file, kept, Platform::Durability::Whole);
        !written.isOk()) {
        Log(Debug::Error) << "Failed to write the console's history in " << file << ": "
                          << written.error().mCode.message();
    }
    history.mFile = disk.openToAppend(file, Platform::AppendStart::Kept);
    return history;
}
} // namespace MWGui
