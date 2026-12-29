#pragma once

#include <vector>

#include <components/vfs/pathutil.hpp>

namespace osg {
class Node;
}

namespace Resource {
class ResourceSystem;
}

namespace Fg {
void morphModel(
    osg::Node& model,
    VFS::Path::NormalizedView mesh,
    const std::vector<float>& symShape,
    const std::vector<float>& asymShape,
    Resource::ResourceSystem& resources
);
}
