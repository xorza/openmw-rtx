#include "writescene.hpp"

#include <sstream>
#include <stdexcept>
#include <system_error>

#include <osgDB/Registry>

#include <components/common/language/result.hpp>
#include <components/disk/filesystem.hpp>
#include <components/platform/wholefile.hpp>

#include "serialize.hpp"

void SceneUtil::writeScene(
    Disk::FileSystem& disk,
    osg::Node* node,
    const std::filesystem::path& filename,
    const std::string& format
) {
    registerSerializers();

    osgDB::ReaderWriter* rw = osgDB::Registry::instance()->getReaderWriterForExtension("osgt");
    if (!rw) {
        throw std::runtime_error("can not find readerwriter for " + format);
    }

    osg::ref_ptr<osgDB::Options> options = new osgDB::Options;
    options->setPluginStringData("fileType", format);
    options->setPluginStringData("WriteImageHint", "UseExternal");

    std::ostringstream text;
    if (const osgDB::ReaderWriter::WriteResult result = rw->writeNode(*node, text, options); !result.success()) {
        throw std::runtime_error("the scene could not be written: " + result.message());
    }
    if (const Result<void, Platform::IoError> written
        = disk.writeWhole(filename, text.view(), Platform::Durability::Whole);
        !written.isOk()) {
        throw std::system_error(written.error().mCode, "the scene could not be written");
    }
}
