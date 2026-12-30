#include "automaps.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include <osg/Array>
#include <osg/CopyOp>
#include <osg/Drawable>
#include <osg/Geometry>
#include <osg/Node>
#include <osg/StateAttribute>
#include <osg/ref_ptr>
#include <osgUtil/TangentSpaceGenerator>

#include <components/misc/strings/algorithm.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/riggeometry.hpp>
#include <components/sceneutil/riggeometryosgaextension.hpp>
#include <components/sceneutil/texturetype.hpp>
#include <components/sceneutil/util.hpp>
#include <components/vfs/pathutil.hpp>

namespace Shader {
namespace {
/// `fileName` with `pattern` before its extension, as a path the VFS can be asked about.
VFS::Path::Normalized companionPath(std::string fileName, const std::string& pattern) {
    Misc::StringUtils::replaceLast(fileName, ".", pattern + ".");
    return VFS::Path::Normalized(fileName);
}

/// The file an Oblivion model's loader takes for `diffuse`'s normal map: `foo_n.dds` beside both
/// `foo.dds` and `foo_green.dds`, as `Misc::ResourceHelpers::getAutoNormalMapNameForTES4` spells it.
VFS::Path::Normalized oblivionNormalPath(std::string_view diffuse) {
    const VFS::Path::Normalized path(diffuse);
    const VFS::Path::NormalizedView view(path);
    const std::string_view stem = view.stem();
    const std::size_t underscore = stem.rfind('_');
    if (underscore == std::string_view::npos) {
        return companionPath(std::string(diffuse), "_n");
    }

    VFS::Path::Normalized base(view.parent());
    base /= stem.substr(0, underscore);
    base.append(view.extension());
    return companionPath(std::string(base.value()), "_n");
}
} // namespace

void appendCompanionPaths(const AutoMapRules& rules, std::string_view diffuse, std::vector<std::string>& into) {
    if (rules.mNormalMaps) {
        into.push_back(companionPath(std::string(diffuse), rules.mNormalHeightMapPattern).value());
        into.push_back(companionPath(std::string(diffuse), rules.mNormalMapPattern).value());
    }
    if (rules.mSpecularMaps) {
        into.push_back(companionPath(std::string(diffuse), rules.mSpecularMapPattern).value());
    }
    into.push_back(oblivionNormalPath(diffuse).value());
}

std::string_view textureNameAt(const osg::StateSet& stateSet, const osg::Texture& texture, std::uint32_t unit) {
    const std::string_view name = SceneUtil::getTextureType(stateSet, texture, unit);
    if ((name.empty() || !SceneUtil::isTextureTypeRecognized(name)) && unit == 0) {
        return "diffuseMap";
    }
    return name;
}

osg::StateSet* getWritableStateSet(osg::Node& node) {
    if (!node.getStateSet()) {
        return node.getOrCreateStateSet();
    }

    osg::ref_ptr<osg::StateSet> newStateSet = new osg::StateSet(*node.getStateSet(), osg::CopyOp::SHALLOW_COPY);
    node.setStateSet(newStateSet);
    return newStateSet.get();
}

bool adjustSourceGeometry(osg::Drawable& drawable, const std::function<bool(osg::Geometry&)>& adjust) {
    if (auto* rig = dynamic_cast<SceneUtil::RigGeometry*>(&drawable)) {
        osg::ref_ptr<osg::Geometry> source = rig->getSourceGeometry();
        if (source != nullptr && adjust(*source)) {
            rig->setSourceGeometry(source);
        }
        return true;
    }

    if (auto* morph = dynamic_cast<SceneUtil::MorphGeometry*>(&drawable)) {
        osg::ref_ptr<osg::Geometry> source = morph->getSourceGeometry();
        if (source != nullptr && adjust(*source)) {
            morph->setSourceGeometry(source);
        }
        return true;
    }

    if (auto* holder = dynamic_cast<SceneUtil::RigGeometryHolder*>(&drawable)) {
        osg::ref_ptr<SceneUtil::OsgaRigGeometry> rigged = holder->getSourceRigGeometry();
        osg::ref_ptr<osg::Geometry> source = rigged->getSourceGeometry();
        if (source != nullptr && adjust(*source)) {
            rigged->setSourceGeometry(std::move(source));
            holder->setSourceRigGeometry(rigged);
        }
        return true;
    }

    return false;
}

MapVisitor::MapVisitor()
    : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}

void MapVisitor::apply(osg::Node& node) {
    const std::int32_t above = mNormalUnit;
    note(node);
    traverse(node);
    mNormalUnit = above;
}

void MapVisitor::apply(osg::Drawable& drawable) {
    const std::int32_t above = mNormalUnit;
    note(drawable);

    // A skinned or morphed drawable's tangents belong on its source geometry: `RigGeometry`
    // poses them from there.
    if (mNormalUnit >= 0
        && !adjustSourceGeometry(drawable, [this](osg::Geometry& source) { return buildTangents(source); })) {
        if (osg::Geometry* geometry = drawable.asGeometry()) {
            buildTangents(*geometry);
        }
    }

    mNormalUnit = above;
}

void MapVisitor::note(const osg::Node& node) {
    const osg::StateSet* const stateSet = node.getStateSet();
    if (stateSet == nullptr) {
        return;
    }

    const osg::StateSet::TextureAttributeList& units = stateSet->getTextureAttributeList();
    for (std::uint32_t unit = 0; unit < units.size(); ++unit) {
        const osg::StateAttribute* attribute = stateSet->getTextureAttribute(unit, osg::StateAttribute::TEXTURE);
        const osg::Texture* texture = attribute != nullptr ? attribute->asTexture() : nullptr;
        if (texture == nullptr) {
            continue;
        }

        const std::string_view name = textureNameAt(*stateSet, *texture, unit);
        if (name == "normalMap" || name == "normalHeightMap") {
            mNormalUnit = static_cast<std::int32_t>(unit);
        }
    }
}

bool MapVisitor::buildTangents(osg::Geometry& geometry) const {
    const std::optional<std::uint32_t> unit = coordinatesFor(geometry, static_cast<std::uint32_t>(mNormalUnit));
    if (!unit.has_value()) {
        return false;
    }

    generateTangents(geometry, *unit);
    return true;
}

std::optional<std::uint32_t> coordinatesFor(const osg::Geometry& geometry, const std::uint32_t unit) {
    if (geometry.getTexCoordArray(unit) != nullptr) {
        return unit;
    }
    if (geometry.getTexCoordArray(0) != nullptr) {
        return 0u;
    }

    const osg::Geometry::ArrayList& arrays = geometry.getTexCoordArrayList();
    for (std::uint32_t found = 0; found < arrays.size(); ++found) {
        if (found != sTangentUnit && arrays[found] != nullptr) {
            return found;
        }
    }
    return std::nullopt;
}

void generateTangents(osg::Geometry& geometry, const std::uint32_t unit) {
    osg::ref_ptr<osgUtil::TangentSpaceGenerator> generator(new osgUtil::TangentSpaceGenerator);
    generator->generate(&geometry, static_cast<std::int32_t>(unit));
    geometry.setTexCoordArray(sTangentUnit, generator->getTangentArray(), osg::Array::BIND_PER_VERTEX);
}
} // namespace Shader
