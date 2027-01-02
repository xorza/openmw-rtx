#include "myguiloglistener.hpp"

#include <cstdint>
#include <format>
#include <iterator>
#include <string_view>

#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>

namespace MyGUIPlatform {
void CustomLogListener::open() {
    mFile = mDisk.openToAppend(mFileName, ::Platform::AppendStart::Emptied);
    if (!mFile.isOpen()) {
        Log(Debug::Error) << "Unable to create MyGUI log with path " << mFileName;
    }
}

void CustomLogListener::close() {
    mFile = {};
}

// Each line is the system's once it is written.
void CustomLogListener::flush() {}

void CustomLogListener::log(
    std::string_view section,
    MyGUI::LogLevel level,
    const tm* time,
    std::string_view message,
    std::string_view file,
    std::int32_t line
) {
    if (!mFile.isOpen()) {
        return;
    }
    mLine.clear();
    std::format_to(
        std::back_inserter(mLine), "{:02}:{:02}:{:02}  |  {}  |  {}  |  {}  |  {}  |  {}\n", time->tm_hour,
        time->tm_min, time->tm_sec, section, std::string_view(level.print()), message, file, line
    );
    mFile.write(mLine);
}

MyGUI::LogLevel LogFacility::getCurrentLogLevel() const {
    switch (Log::sMinDebugLevel) {
        case Debug::Error:
            return MyGUI::LogLevel::Error;
        case Debug::Warning:
            return MyGUI::LogLevel::Warning;
        default:
            return MyGUI::LogLevel::Info;
    }
}
} // namespace MyGUIPlatform
