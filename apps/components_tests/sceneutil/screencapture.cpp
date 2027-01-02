#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <mutex>
#include <ostream>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Image>
#include <osg/ref_ptr>
#include <osgDB/Options>
#include <osgDB/ReaderWriter>
#include <osgDB/Registry>

#include <components/common/language/result.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>
#include <components/sceneutil/screencapture.hpp>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>

namespace SceneUtil {
namespace {
/// Writes an image as its width in words.
class WidthWriter : public osgDB::ReaderWriter {
public:
    WidthWriter() { supportsExtension("width", "a test's own"); }

    WriteResult
    writeImage(const osg::Image& image, std::ostream& stream, const osgDB::Options* /*options*/) const override {
        if (image.s() == 0) {
            return WriteResult::ERROR_IN_WRITING_FILE;
        }
        stream << image.s() << " wide";
        return WriteResult::FILE_SAVED;
    }
};

/// **A screenshot takes the first number that is free, and one that could not be encoded leaves no file**: it is told
/// with an empty name.
TEST(ScreenCaptureTest, aScreenshotTakesTheFirstFreeNumberAndAFailedOneLeavesNoFile) {
    const osg::ref_ptr<WidthWriter> writer = new WidthWriter;
    osgDB::Registry::instance()->addReaderWriter(writer);

    const std::filesystem::path folder = TestingOpenMW::outputDir() / "screenshots";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    Disk::FileSystem disk;
    ASSERT_TRUE(disk.writeWhole(folder / "screenshot001.width", "kept", Platform::Durability::Whole).isOk());

    std::vector<std::string> told;
    const osg::ref_ptr<WriteScreenshotToFileOperation> operation = new WriteScreenshotToFileOperation(
        disk, folder, "width", [&](const std::string& name) { told.push_back(name); }
    );
    const osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(3, 1, 1, GL_RGB, GL_UNSIGNED_BYTE);
    (*operation)(*image, 0);
    (*operation)(*image, 0);
    (*operation)(*osg::ref_ptr<osg::Image>(new osg::Image), 0);

    EXPECT_EQ(told, (std::vector<std::string>{ "screenshot000.width", "screenshot002.width", "" }));
    EXPECT_EQ(disk.readText(folder / "screenshot000.width").value(), "3 wide");
    EXPECT_EQ(disk.readText(folder / "screenshot001.width").value(), "kept");
    EXPECT_EQ(disk.readText(folder / "screenshot002.width").value(), "3 wide");
    EXPECT_FALSE(disk.exists(folder / "screenshot003.width"));
    osgDB::Registry::instance()->removeReaderWriter(writer);
}

/// **Screenshots written at once each take a number of their own**, as the work queue may have several workers: each
/// picture stands, under the name it was told with.
TEST(ScreenCaptureTest, screenshotsWrittenAtOnceEachTakeANumber) {
    constexpr std::size_t shots = 64;
    const osg::ref_ptr<WidthWriter> writer = new WidthWriter;
    osgDB::Registry::instance()->addReaderWriter(writer);

    const std::filesystem::path folder = TestingOpenMW::outputDir() / "screenshots at once";
    std::filesystem::remove_all(folder);
    std::filesystem::create_directories(folder);
    Disk::FileSystem disk;

    Mutex telling{ "test names" };
    std::set<std::string> told;
    const osg::ref_ptr<WriteScreenshotToFileOperation> operation
        = new WriteScreenshotToFileOperation(disk, folder, "width", [&](const std::string& name) {
              const std::scoped_lock hold(telling);
              told.insert(name);
          });
    std::vector<osg::ref_ptr<osg::Image>> images;
    for (std::size_t at = 0; at < shots; ++at) {
        images.emplace_back(new osg::Image)
            ->allocateImage(static_cast<std::int32_t>(at) + 1, 1, 1, GL_RGB, GL_UNSIGNED_BYTE);
    }
    Threads::ThreadSystem threads(8);
    threads.runInParallel(
        "shot", shots, Threads::Hands::Every, Threads::Priority::Normal, std::stop_token(), [] { return 0; },
        [&](const std::size_t at) { (*operation)(*images[at], 0); }
    );

    std::set<std::string> names;
    std::set<std::string> texts;
    std::set<std::string> owed;
    for (std::size_t at = 0; at < shots; ++at) {
        names.insert(std::format("screenshot{:03}.width", at));
        owed.insert(std::format("{} wide", at + 1));
        const Result<std::string, Platform::IoError> text
            = disk.readText(folder / std::format("screenshot{:03}.width", at));
        texts.insert(text.isOk() ? text.value() : "no file");
    }
    EXPECT_EQ(told, names);
    EXPECT_EQ(texts, owed);
    osgDB::Registry::instance()->removeReaderWriter(writer);
}
} // namespace
} // namespace SceneUtil
