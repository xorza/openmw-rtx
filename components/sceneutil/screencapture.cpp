#include "screencapture.hpp"

#include <atomic>
#include <cassert>
#include <cstdint>
#include <filesystem>
#include <format>
#include <sstream>
#include <string>
#include <utility>

#include <osg/Image>
#include <osg/ref_ptr>
#include <osgDB/ReaderWriter>
#include <osgDB/Registry>

#include <components/common/language/result.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>

#include "workqueue.hpp"

namespace {
class ScreenCaptureWorkItem : public SceneUtil::WorkItem {
public:
    ScreenCaptureWorkItem(
        const osg::ref_ptr<osgViewer::ScreenCaptureHandler::CaptureOperation>& impl,
        const osg::Image& image,
        std::uint32_t contextId
    )
        : mImpl(impl)
        , mImage(new osg::Image(image))
        , mContextId(contextId) {
        assert(mImpl != nullptr);
    }

    void doWork() override {
        if (mAborted) {
            return;
        }

        try {
            (*mImpl)(*mImage, mContextId);
        } catch (const std::exception& e) {
            Log(Debug::Error) << "ScreenCaptureWorkItem exception: " << e.what();
        }
    }

    void abort() override { mAborted = true; }

private:
    const osg::ref_ptr<osgViewer::ScreenCaptureHandler::CaptureOperation> mImpl;
    const osg::ref_ptr<const osg::Image> mImage;
    const std::uint32_t mContextId;
    std::atomic_bool mAborted{ false };
};

/// Writes `image` under the first number that is free in `folder`, and answers its name, none where it failed.
std::string writeScreenshotToFile(
    Disk::FileSystem& disk,
    Mutex& naming,
    const std::filesystem::path& folder,
    const std::string& format,
    const osg::Image& image
) {
    osgDB::ReaderWriter* readerwriter = osgDB::Registry::instance()->getReaderWriterForExtension(format);
    if (!readerwriter) {
        Log(Debug::Error) << "Error: Can't write screenshot, no '" << format << "' readerwriter found";
        return {};
    }

    std::ostringstream encoded;
    const osgDB::ReaderWriter::WriteResult result = readerwriter->writeImage(image, encoded);
    if (!result.success()) {
        Log(Debug::Error) << "Error: Can't write screenshot: " << result.message() << " code " << result.status();
        return {};
    }

    const std::scoped_lock hold(naming);
    std::int32_t shotCount = 0;
    std::string name;
    do {
        name = std::format("screenshot{:03}.{}", shotCount++, format);
    } while (disk.exists(folder / name));

    if (const Result<void, Platform::IoError> written
        = disk.writeWhole(folder / name, encoded.view(), Platform::Durability::Whole);
        !written.isOk()) {
        Log(Debug::Error) << "Error: Can't write screenshot " << folder / name << ": "
                          << written.error().mCode.message();
        return {};
    }

    return name;
}
} // namespace

namespace SceneUtil {
WriteScreenshotToFileOperation::WriteScreenshotToFileOperation(
    Disk::FileSystem& disk,
    std::filesystem::path screenshotPath,
    std::string screenshotFormat,
    std::function<void(std::string)> callback
)
    : mDisk(disk)
    , mScreenshotPath(std::move(screenshotPath))
    , mScreenshotFormat(std::move(screenshotFormat))
    , mCallback(std::move(callback)) {}

void WriteScreenshotToFileOperation::operator()(const osg::Image& image, const std::uint32_t /*contextId*/) {
    std::string fileName;
    try {
        fileName = writeScreenshotToFile(mDisk, mNaming, mScreenshotPath, mScreenshotFormat, image);
    } catch (const std::exception& e) {
        Log(Debug::Error) << "Failed to write screenshot to file with path=\"" << mScreenshotPath << "\", format=\""
                          << mScreenshotFormat << "\": " << e.what();
    }
    mCallback(fileName);
    if (!fileName.empty()) {
        Log(Debug::Info) << mScreenshotPath / fileName << " has been saved";
    }
}

AsyncScreenCaptureOperation::AsyncScreenCaptureOperation(
    std::shared_ptr<WorkQueue> queue,
    osg::ref_ptr<CaptureOperation> impl
)
    : mQueue(std::move(queue))
    , mImpl(std::move(impl)) {
    assert(mQueue != nullptr);
    assert(mImpl != nullptr);
}

AsyncScreenCaptureOperation::~AsyncScreenCaptureOperation() {
    stop();
}

void AsyncScreenCaptureOperation::stop() {
    for (const std::shared_ptr<SceneUtil::WorkItem>& item : *mWorkItems.lockConst()) {
        item->abort();
    }

    for (const std::shared_ptr<SceneUtil::WorkItem>& item : *mWorkItems.lockConst()) {
        item->waitTillDone();
    }
}

void AsyncScreenCaptureOperation::operator()(const osg::Image& image, const std::uint32_t contextId) {
    std::shared_ptr<SceneUtil::WorkItem> item = std::make_shared<ScreenCaptureWorkItem>(mImpl, image, contextId);
    mQueue->addWorkItem(item);
    const auto isDone = [](const std::shared_ptr<SceneUtil::WorkItem>& v) { return v->isDone(); };
    const auto workItems = mWorkItems.lock();
    workItems->erase(std::remove_if(workItems->begin(), workItems->end(), isDone), workItems->end());
    workItems->emplace_back(std::move(item));
}
} // namespace SceneUtil
