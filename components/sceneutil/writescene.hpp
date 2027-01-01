#pragma once

#include <filesystem>

namespace Disk {
class FileSystem;
}

namespace osg {
class Node;
}

namespace SceneUtil {

/// Writes the scene under `node` as `filename`, its images beside it. Throws where it cannot.
void writeScene(
    Disk::FileSystem& disk,
    osg::Node* node,
    const std::filesystem::path& filename,
    const std::string& format
);

} // namespace SceneUtil
