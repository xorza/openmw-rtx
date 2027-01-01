#include <filesystem>
#include <ostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Image>
#include <osg/ref_ptr>
#include <osgDB/Options>
#include <osgDB/ReaderWriter>
#include <osgDB/Registry>

#include <components/disk/filesystem.hpp>
#include <components/sceneutil/screencapture.hpp>
#include <components/testing/util.hpp>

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
} // namespace
} // namespace SceneUtil
