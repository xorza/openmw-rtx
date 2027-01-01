#pragma once

#include <filesystem>
#include <memory>
#include <string>

#include <components/vfs/pathutil.hpp>

namespace Disk {
class FileSystem;
}

namespace osgViewer {
class Viewer;
}

namespace osg {
class Group;
}

namespace Resource {
class ImageManager;
}

namespace MyGUI {
class LogManager;
}

namespace VFS {
class Manager;
}

namespace MyGUIPlatform {

class GuiRenderManager;
class DataManager;
class LogFacility;

class Platform {
public:
    /// @param logName where MyGUI's log is written, and nowhere where it is empty.
    Platform(
        Disk::FileSystem& disk,
        std::unique_ptr<GuiRenderManager> renderManager,
        const VFS::Manager* vfs,
        VFS::Path::NormalizedView resourcePath,
        const std::filesystem::path& logName
    );

    ~Platform();

    void shutdown();

    GuiRenderManager* getRenderManagerPtr();

    DataManager* getDataManagerPtr();

private:
    std::unique_ptr<LogFacility> mLogFacility;
    std::unique_ptr<MyGUI::LogManager> mLogManager;
    std::unique_ptr<DataManager> mDataManager;
    std::unique_ptr<GuiRenderManager> mRenderManager;
};

} // namespace MyGUIPlatform
