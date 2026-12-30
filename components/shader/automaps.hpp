#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/StateSet>

namespace osg {
class Drawable;
class Geometry;
class Texture;
} // namespace osg

namespace Shader {
/// The name a shader reads the texture at `unit` by: its `SceneUtil::TextureType`, or
/// `diffuseMap` at unit nought where that is not one `SceneUtil::isTextureTypeRecognized` knows.
/// Good for as long as the state set is.
std::string_view textureNameAt(const osg::StateSet& stateSet, const osg::Texture& texture, std::uint32_t unit);

/// `node`'s state set to change: the node's own where it has none yet, and a shallow copy set on
/// the node where it has one, because that one may be shared or already drawn.
osg::StateSet* getWritableStateSet(osg::Node& node);

/// The `[Shaders]` switches and patterns that lead from a diffuse texture's file name to its
/// companion maps: `foo.dds` to `foo_nh.dds`, or to `foo_n.dds` where there is no `_nh`, and to
/// `foo_spec.dds`. The loaders attach the maps, by these rules and the game's the file is of
/// (`NifOsg::Loader::setAutoUseNormalMaps`), whichever renderer draws them.
struct AutoMapRules {
    bool mNormalMaps = false;
    std::string mNormalMapPattern;
    std::string mNormalHeightMapPattern;

    bool mSpecularMaps = false;
    std::string mSpecularMapPattern;
};

/// Appends to `into` every file the loaders may lead `diffuse`, a diffuse map's file name, to under
/// `rules`, whether or not one stands there: the files the maps attached beside it depend on. That
/// includes the normal map an Oblivion model's loader looks for whatever `rules` say
/// (`Misc::ResourceHelpers::getAutoNormalMapNameForTES4`).
void appendCompanionPaths(const AutoMapRules& rules, std::string_view diffuse, std::vector<std::string>& into);

/// Runs `adjust` on the geometry a skinned or morphed `drawable` is drawn from, and sets that
/// geometry again where `adjust` answers that it changed it: the copies the drawable draws from
/// are made when it is set. False where `drawable` is neither, and `adjust` did not run.
bool adjustSourceGeometry(osg::Drawable& drawable, const std::function<bool(osg::Geometry&)>& adjust);

/// The texture unit whose coordinate array holds a geometry's tangents, which is where
/// `ShaderVisitor` puts them and where `SceneUtil::RigGeometry` poses them from.
inline constexpr std::uint32_t sTangentUnit = 7;

/// The unit whose coordinates `geometry`'s unit `unit` is read through: its own, or unit nought's,
/// or the first other than `sTangentUnit` (whose array holds tangents once built). Nothing where the
/// geometry has no coordinates. The one rule for both renderers (`ShaderVisitor::adjustGeometry` and
/// `MapVisitor`).
std::optional<std::uint32_t> coordinatesFor(const osg::Geometry& geometry, std::uint32_t unit);

/// Builds `geometry`'s tangents at `sTangentUnit` with `osgUtil::TangentSpaceGenerator`, from
/// the coordinates at `unit`, which the caller found it has.
void generateTangents(osg::Geometry& geometry, std::uint32_t unit);

/// What a renderer that runs no `ShaderVisitor` still needs of it: the tangents a normal map is
/// read through, the content's own or one its loader attached, built as the shader visitor builds
/// them.
class MapVisitor : public osg::NodeVisitor {
public:
    MapVisitor();

    void apply(osg::Node& node) override;
    void apply(osg::Drawable& drawable) override;

private:
    /// Notes the normal map `node`'s own state set binds, where it binds one.
    void note(const osg::Node& node);

    /// Builds `geometry`'s tangents at `sTangentUnit` with `osgUtil::TangentSpaceGenerator`,
    /// from the coordinates the normal map in force reads, as `ShaderVisitor::adjustGeometry`
    /// does. Answers whether it built any.
    bool buildTangents(osg::Geometry& geometry) const;

    /// The unit of the normal map in force at the node being visited, or -1 where there is
    /// none: set by the nearest state set that binds one and carried down to what it shades, as
    /// the shader visitor carries its requirements.
    std::int32_t mNormalUnit = -1;
};
} // namespace Shader
