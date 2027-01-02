#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include <osg/ref_ptr>
#include <osgViewer/ViewerEventHandlers>

#include <components/common/locking/mutex.hpp>
#include <components/threads/guarded.hpp>

namespace Disk {
class FileSystem;
}

namespace osg {
class Image;
}

namespace SceneUtil {
class WorkQueue;
class WorkItem;

class WriteScreenshotToFileOperation : public osgViewer::ScreenCaptureHandler::CaptureOperation {
public:
    WriteScreenshotToFileOperation(
        Disk::FileSystem& disk,
        std::filesystem::path screenshotPath,
        std::string screenshotFormat,
        std::function<void(std::string)> callback
    );

    void operator()(const osg::Image& image, std::uint32_t contextId) override;

private:
    Disk::FileSystem& mDisk;
    const std::filesystem::path mScreenshotPath;
    const std::string mScreenshotFormat;
    const std::function<void(std::string)> mCallback;

    /// Held from a name's choice until its file stands, as two workers would else take one name.
    Mutex mNaming{ "screenshot name" };
};

class AsyncScreenCaptureOperation : public osgViewer::ScreenCaptureHandler::CaptureOperation {
public:
    AsyncScreenCaptureOperation(
        std::shared_ptr<SceneUtil::WorkQueue> queue,
        osg::ref_ptr<osgViewer::ScreenCaptureHandler::CaptureOperation> impl
    );

    ~AsyncScreenCaptureOperation() override;
    AsyncScreenCaptureOperation(const AsyncScreenCaptureOperation&) = delete;
    AsyncScreenCaptureOperation& operator=(const AsyncScreenCaptureOperation&) = delete;

    void stop();

    void operator()(const osg::Image& image, std::uint32_t contextId) override;

private:
    const std::shared_ptr<SceneUtil::WorkQueue> mQueue;
    const osg::ref_ptr<osgViewer::ScreenCaptureHandler::CaptureOperation> mImpl;
    Threads::ScopeGuarded<std::vector<std::shared_ptr<SceneUtil::WorkItem>>> mWorkItems{ "screen captures" };
};
} // namespace SceneUtil
