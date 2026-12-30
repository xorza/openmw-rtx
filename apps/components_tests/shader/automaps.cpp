#include <array>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/GL>
#include <osg/Geode>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/PrimitiveSet>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <components/sceneutil/riggeometry.hpp>
#include <components/sceneutil/texturetype.hpp>
#include <components/shader/automaps.hpp>

namespace Shader {
namespace {
const AutoMapRules sEverything{
    .mNormalMaps = true,
    .mNormalMapPattern = "_n",
    .mNormalHeightMapPattern = "_nh",
    .mSpecularMaps = true,
    .mSpecularMapPattern = "_spec",
};

/// A texture over an image that only carries `name`, which is all a reader of the type takes of it.
osg::ref_ptr<osg::Texture2D> named(const std::string& name) {
    osg::ref_ptr<osg::Image> image = new osg::Image;
    image->setFileName(name);
    return new osg::Texture2D(image);
}

/// **Every file the loaders may lead a diffuse map to is listed**, whether or not one stands there:
/// `_nh`, `_n` and `_spec` as the switches allow, and the normal map an Oblivion model's loader looks
/// for whatever they say, which drops a last `_` suffix of the stem.
TEST(ShaderAutoMapsTest, everyCompanionTheLoadersMayReadIsListed) {
    const auto listed = [](const AutoMapRules& rules, const std::string& diffuse) {
        std::vector<std::string> into;
        appendCompanionPaths(rules, diffuse, into);
        std::string text;
        for (const std::string& path : into) {
            text += path + " ";
        }
        return text;
    };

    EXPECT_EQ(
        listed(sEverything, "textures/stone.dds"),
        "textures/stone_nh.dds textures/stone_n.dds textures/stone_spec.dds textures/stone_n.dds "
    );
    EXPECT_EQ(
        listed(sEverything, "textures/stone_green.dds"),
        "textures/stone_green_nh.dds textures/stone_green_n.dds textures/stone_green_spec.dds textures/stone_n.dds "
    );

    AutoMapRules nothing = sEverything;
    nothing.mNormalMaps = false;
    nothing.mSpecularMaps = false;
    EXPECT_EQ(listed(nothing, "textures/stone_green.dds"), "textures/stone_n.dds ")
        << "an Oblivion model's normal map is looked for with every switch off";
}

/// A unit square in the plane of x and y, facing up, its two triangles counter-clockwise.
osg::ref_ptr<osg::Geometry> makeSquare() {
    osg::ref_ptr<osg::Vec3Array> positions = new osg::Vec3Array;
    positions->push_back(osg::Vec3f(0.0f, 0.0f, 0.0f));
    positions->push_back(osg::Vec3f(1.0f, 0.0f, 0.0f));
    positions->push_back(osg::Vec3f(1.0f, 1.0f, 0.0f));
    positions->push_back(osg::Vec3f(0.0f, 1.0f, 0.0f));

    osg::ref_ptr<osg::DrawElementsUShort> triangles = new osg::DrawElementsUShort(GL_TRIANGLES);
    for (const std::uint16_t index : std::array<std::uint16_t, 6>{ 0, 1, 2, 0, 2, 3 }) {
        triangles->push_back(index);
    }

    osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
    normals->resize(4, osg::Vec3f(0.0f, 0.0f, 1.0f));

    osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
    geometry->setVertexArray(positions);
    geometry->setNormalArray(normals, osg::Array::BIND_PER_VERTEX);
    geometry->addPrimitiveSet(triangles);
    return geometry;
}

/// The square's corners as texture coordinates, `u` along x — or against it, `mirrored`,
/// which is a texture flipped across the face.
osg::ref_ptr<osg::Vec2Array> squareCoordinates(bool mirrored) {
    osg::ref_ptr<osg::Vec2Array> coordinates = new osg::Vec2Array;
    for (const osg::Vec2f corner : { osg::Vec2f(0, 0), osg::Vec2f(1, 0), osg::Vec2f(1, 1), osg::Vec2f(0, 1) }) {
        coordinates->push_back(mirrored ? osg::Vec2f(1.0f - corner.x(), corner.y()) : corner);
    }
    return coordinates;
}

/// What `geometry` carries at the tangents' unit, as text: one tangent per vertex, or
/// `none`.
std::string tangentsOf(const osg::Geometry& geometry) {
    const auto* tangents = dynamic_cast<const osg::Vec4Array*>(geometry.getTexCoordArray(sTangentUnit));
    if (tangents == nullptr) {
        return "none";
    }

    std::string text;
    for (const osg::Vec4f& tangent : *tangents) {
        text += "(" + std::to_string(static_cast<std::int32_t>(tangent.x())) + " "
            + std::to_string(static_cast<std::int32_t>(tangent.y())) + " "
            + std::to_string(static_cast<std::int32_t>(tangent.z())) + " "
            + std::to_string(static_cast<std::int32_t>(tangent.w())) + ")";
    }
    return text;
}

/// Binds `diffuse` at unit nought of `stateSet` and, where it is named, `normalMap` at unit one, typed
/// as the loader types a normal map it attached.
void bind(osg::StateSet& stateSet, const std::string& diffuse, const std::string& normalMap) {
    stateSet.setTextureAttributeAndModes(0, named(diffuse));
    if (!normalMap.empty()) {
        stateSet.setTextureAttributeAndModes(1, named(normalMap));
        stateSet.setTextureAttribute(1, new SceneUtil::TextureType("normalMap"));
    }
}

/// **A drawable a normal map is read through gains the tangents the rasterizer's shader
/// visitor would build, and no other drawable gains any.** The square's `u` runs along x
/// and `v` along y, so its tangent is x at every corner and `cross(N, T) = cross(z, x) = y`
/// is its bitangent: the handedness is one. Mirrored, `u` runs against x, the tangent is
/// minus x, and `cross(z, -x) = -y` is against `v`, which is what a handedness of minus one
/// turns back. Every value is exact, because every sum the generator takes is of whole
/// numbers.
///
/// The coordinates are the normal map's own unit's where it has some, and unit nought's
/// where it has none. A normal map is in force below the state set that binds it and not
/// beside it, and a skinned drawable carries its tangents on the source geometry it is
/// posed from.
TEST(ShaderAutoMapsTest, aNormalMapBringsTheTangentsItIsReadThrough) {
    const std::string alongX = "(1 0 0 1)(1 0 0 1)(1 0 0 1)(1 0 0 1)";
    const std::string againstX = "(-1 0 0 -1)(-1 0 0 -1)(-1 0 0 -1)(-1 0 0 -1)";

    /// The square under a node whose state set holds `diffuse`, with `normalMap` bound at
    /// unit one where it is named, and coordinates at unit one where `atOne` is not null.
    const auto visited = [&](const std::string& diffuse, const std::string& normalMap, bool mirrored,
                             const osg::ref_ptr<osg::Vec2Array>& atOne) {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        bind(*geode->getOrCreateStateSet(), diffuse, normalMap);

        osg::ref_ptr<osg::Geometry> square = makeSquare();
        square->setTexCoordArray(0, squareCoordinates(mirrored));
        if (atOne != nullptr) {
            square->setTexCoordArray(1, atOne);
        }
        geode->addDrawable(square);

        MapVisitor visitor;
        geode->accept(visitor);
        return tangentsOf(*square);
    };

    EXPECT_EQ(visited("textures/stone.dds", "textures/stone_n.dds", false, nullptr), alongX);
    EXPECT_EQ(visited("textures/stone.dds", "textures/stone_n.dds", true, nullptr), againstX);
    EXPECT_EQ(visited("textures/sand.dds", {}, false, nullptr), "none")
        << "a drawable no normal map is read through gained tangents";

    // Read through unit one's coordinates, which are mirrored where unit nought's are not.
    EXPECT_EQ(visited("textures/sand.dds", "textures/sand_n.dds", false, squareCoordinates(true)), againstX);
    EXPECT_EQ(visited("textures/sand.dds", "textures/sand_n.dds", false, nullptr), alongX)
        << "unit one has no coordinates, so unit nought's are read";

    // No coordinates at all: nothing to build from, and nothing is built.
    {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        bind(*geode->getOrCreateStateSet(), "textures/stone.dds", "textures/stone_n.dds");
        osg::ref_ptr<osg::Geometry> square = makeSquare();
        geode->addDrawable(square);
        MapVisitor visitor;
        geode->accept(visitor);
        EXPECT_EQ(tangentsOf(*square), "none") << "tangents from no coordinates";
    }

    // Two siblings: the first's normal map is not the second's.
    {
        osg::ref_ptr<osg::Group> group = new osg::Group;
        osg::ref_ptr<osg::Geode> mapped = new osg::Geode;
        bind(*mapped->getOrCreateStateSet(), "textures/stone.dds", "textures/stone_n.dds");
        osg::ref_ptr<osg::Geometry> first = makeSquare();
        first->setTexCoordArray(0, squareCoordinates(false));
        mapped->addDrawable(first);
        osg::ref_ptr<osg::Geode> plain = new osg::Geode;
        osg::ref_ptr<osg::Geometry> second = makeSquare();
        second->setTexCoordArray(0, squareCoordinates(false));
        plain->addDrawable(second);
        group->addChild(mapped);
        group->addChild(plain);

        MapVisitor visitor;
        group->accept(visitor);
        EXPECT_EQ(tangentsOf(*first), alongX);
        EXPECT_EQ(tangentsOf(*second), "none") << "a normal map reached past its own subtree";
    }

    // **Which unit's coordinates a unit is read through**, the rule both renderers share:
    // its own, unit nought's, then the first other than the tangents' unit, then none.
    {
        const auto coordinatesAt = [](std::initializer_list<std::uint32_t> units, std::uint32_t unit) {
            osg::ref_ptr<osg::Geometry> square = makeSquare();
            for (const std::uint32_t at : units) {
                square->setTexCoordArray(at, squareCoordinates(false));
            }
            return coordinatesFor(*square, unit);
        };
        EXPECT_EQ(coordinatesAt({ 0, 1 }, 1), 1u);
        EXPECT_EQ(coordinatesAt({ 0, 2 }, 1), 0u);
        EXPECT_EQ(coordinatesAt({ 3, 5 }, 1), 3u);
        EXPECT_EQ(coordinatesAt({ sTangentUnit, 9 }, 1), 9u) << "tangents read as coordinates";
        EXPECT_EQ(coordinatesAt({ sTangentUnit }, 1), std::nullopt);
        EXPECT_EQ(coordinatesAt({}, 0), std::nullopt);
    }

    // A skinned square: the tangents on the source geometry it is posed from.
    {
        osg::ref_ptr<osg::Geode> geode = new osg::Geode;
        bind(*geode->getOrCreateStateSet(), "textures/stone.dds", "textures/stone_n.dds");
        osg::ref_ptr<osg::Geometry> source = makeSquare();
        source->setTexCoordArray(0, squareCoordinates(true));
        osg::ref_ptr<SceneUtil::RigGeometry> rig = new SceneUtil::RigGeometry;
        rig->setSourceGeometry(source);
        geode->addDrawable(rig);

        MapVisitor visitor;
        geode->accept(visitor);
        EXPECT_EQ(tangentsOf(*rig->getSourceGeometry()), againstX);
    }
}
} // namespace
} // namespace Shader
