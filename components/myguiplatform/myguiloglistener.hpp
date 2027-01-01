#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

#include <MyGUI_ConsoleLogListener.h>
#include <MyGUI_ILogListener.h>
#include <MyGUI_LevelLogFilter.h>
#include <MyGUI_LogSource.h>

#include <components/platform/appendfile.hpp>

namespace Disk {
class FileSystem;
}

namespace MyGUIPlatform {

/// \brief  Custom MyGUI::ILogListener interface implementation
/// being able to portably handle UTF-8 encoded path.
/// \todo try patching MyGUI to make this easier
class CustomLogListener : public MyGUI::ILogListener {
public:
    CustomLogListener(Disk::FileSystem& disk, std::filesystem::path name)
        : mDisk(disk)
        , mFileName(std::move(name)) {}

    ~CustomLogListener() override = default;

    void open() override;
    void close() override;
    void flush() override;

    void log(
        std::string_view section,
        MyGUI::LogLevel level,
        const struct tm* time,
        std::string_view message,
        std::string_view file,
        std::int32_t line
    ) override;

private:
    Disk::FileSystem& mDisk;
    ::Platform::AppendFile mFile;
    std::filesystem::path mFileName;

    /// The line being written, kept for its capacity.
    std::string mLine;
};

/// \brief Helper class holding data that required during
/// MyGUI log creation
class LogFacility {
    MyGUI::ConsoleLogListener mConsole;
    CustomLogListener mFile;
    MyGUI::LevelLogFilter mFilter;
    MyGUI::LogSource mSource;

    MyGUI::LogLevel getCurrentLogLevel() const;

public:
    LogFacility(Disk::FileSystem& disk, const std::filesystem::path& output, bool console)
        : mFile(disk, output) {
        mConsole.setEnabled(console);
        mFilter.setLoggingLevel(getCurrentLogLevel());

        mSource.addLogListener(&mFile);
        mSource.addLogListener(&mConsole);
        mSource.setLogFilter(&mFilter);

        mSource.open();
    }

    MyGUI::LogSource* getSource() { return &mSource; }
};

} // namespace MyGUIPlatform
