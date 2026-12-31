#include <cstdint>
#include <vector>

#include <gtest/gtest.h>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <osg/Array>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/PolygonMode>
#include <osg/PrimitiveSet>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <apps/openmw/mwrender/rtx/world/debugwalk.hpp>
#include <apps/openmw/mwrender/vismask.hpp>
#include <components/convert/convert.hpp>
#include <components/measures/worldposition.hpp>
#include <components/rtx/frame/debuglines.hpp>
#include <components/rtx/scene/sceneorigin.hpp>

namespace MWRender {
namespace {
/// The view mask the game culls its world by.
constexpr std::uint32_t sView = ~(Mask_UpdateVisitor | Mask_SimpleWater);

/// A geometry of `positions`, painted `colours` per vertex where there are as many, or the
/// first over the whole where there is one, drawn as `mode`.
osg::ref_ptr<osg::Geometry> drawn(
    const std::vector<osg::Vec3f>& positions,
    const std::vector<osg::Vec4f>& colours,
    const GLenum mode
) {
    osg::ref_ptr<osg::Geometry> geometry = new osg::Geometry;
    geometry->setVertexArray(new osg::Vec3Array(positions.begin(), positions.end()));
    geometry->setColorArray(
        new osg::Vec4Array(colours.begin(), colours.end()),
        colours.size() == positions.size() ? osg::Array::BIND_PER_VERTEX : osg::Array::BIND_OVERALL
    );
    geometry->addPrimitiveSet(new osg::DrawArrays(mode, 0, static_cast<std::int32_t>(positions.size())));
    return geometry;
}

/// The walk reads every debug geometry under the root by the transform in force at it,
/// takes a strip and a quad apart into lines and triangles, keeps each vertex's own colour
/// or the one over the whole, and enters nothing that is not a debug node. A colour's alpha
/// is read only under `GL_BLEND`, as the rasterizer reads it: the cell borders paint at an
/// alpha of nought and draw opaque, and the navmesh blends.
///
/// Under a node of `Mask_Debug` alone, culled by the view's mask, as the rasterizer's cull draws them:
/// a scene root beside the debug nodes holds the world, and reading it would read every mesh as a
/// line drawing. A border's line under a `Mask_Terrain` group is read where the view keeps the ground,
/// and not under `tws`; the ground's own geometry beside it is never read.
TEST(RtxDebugWalkTest, theWalkReadsDebugGeometryByItsTransformAndNothingElse) {
    osg::ref_ptr<osg::Group> root = new osg::Group;

    // A pathgrid's lines, moved a hundred along x, under the debug mask.
    osg::ref_ptr<osg::MatrixTransform> moved = new osg::MatrixTransform(osg::Matrix::translate(100.0, 0.0, 0.0));
    moved->setNodeMask(Mask_Debug);
    moved->addChild(drawn(
        { osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 10.0f, 0.0f), osg::Vec3f(0.0f, 20.0f, 0.0f) },
        { osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f), osg::Vec4f(0.0f, 1.0f, 0.0f, 0.0f), osg::Vec4f(0.0f, 0.0f, 1.0f, 1.0f) },
        GL_LINE_STRIP
    ));
    root->addChild(moved);

    // A navmesh's quad, one colour over the whole, straight under the root.
    osg::ref_ptr<osg::Geometry> quad = drawn(
        { osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 1.0f, 0.0f),
            osg::Vec3f(0.0f, 1.0f, 0.0f) },
        { osg::Vec4f(0.5f, 0.5f, 0.5f, 0.25f) }, GL_QUADS
    );
    quad->setNodeMask(Mask_Debug);
    quad->getOrCreateStateSet()->setMode(GL_BLEND, osg::StateAttribute::ON);
    root->addChild(quad);

    // The scene, which is not a debug node and is not read.
    osg::ref_ptr<osg::Geometry> scene
        = drawn({ osg::Vec3f(), osg::Vec3f(), osg::Vec3f() }, { osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f) }, GL_TRIANGLES);
    scene->setNodeMask(Mask_Scene);
    root->addChild(scene);

    // A cell border under the terrain's group, beside the ground's own mesh.
    osg::ref_ptr<osg::Group> terrain = new osg::Group;
    terrain->setNodeMask(Mask_Terrain);
    osg::ref_ptr<osg::Geometry> border = drawn(
        { osg::Vec3f(0.0f, 0.0f, 5.0f), osg::Vec3f(8.0f, 0.0f, 5.0f) }, { osg::Vec4f(1.0f, 1.0f, 0.0f, 1.0f) }, GL_LINES
    );
    border->setNodeMask(Mask_Debug);
    terrain->addChild(border);
    terrain->addChild(
        drawn({ osg::Vec3f(), osg::Vec3f(), osg::Vec3f() }, { osg::Vec4f(1.0f, 1.0f, 1.0f, 1.0f) }, GL_TRIANGLES)
    );

    osg::ref_ptr<osg::Group> bordered = new osg::Group;
    bordered->addChild(terrain);
    DebugWalk walk;
    const Rtx::DebugLines shown = walk.walk(*bordered, sView, Rtx::SceneOrigin());
    ASSERT_EQ(shown.mLines.size(), 2u) << "the border under the ground the view keeps";
    EXPECT_EQ(shown.mLines[1].mPosition, glm::vec3(8.0f, 0.0f, 5.0f));
    EXPECT_TRUE(shown.mTriangles.empty()) << "the ground's own mesh is no debug node";
    EXPECT_TRUE(walk.walk(*bordered, sView & ~Mask_Terrain, Rtx::SceneOrigin()).empty()) << "a border under `tws`";

    const Rtx::DebugLines lines = walk.walk(*root, sView, Rtx::SceneOrigin());

    // A strip of three is two lines of two vertices, each where the transform put it and
    // each its own colour, opaque where nothing blends.
    ASSERT_EQ(lines.mLines.size(), 4u);
    EXPECT_EQ(lines.mLines[0].mPosition, glm::vec3(100.0f, 0.0f, 0.0f));
    EXPECT_EQ(lines.mLines[1].mPosition, glm::vec3(100.0f, 10.0f, 0.0f));
    EXPECT_EQ(lines.mLines[2].mPosition, glm::vec3(100.0f, 10.0f, 0.0f));
    EXPECT_EQ(lines.mLines[3].mPosition, glm::vec3(100.0f, 20.0f, 0.0f));
    EXPECT_EQ(lines.mLines[0].mColour, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_EQ(lines.mLines[1].mColour, glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));
    EXPECT_EQ(lines.mLines[3].mColour, glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
    EXPECT_EQ(lines.mLines[0].mHidden, 0.0f) << "an opaque line is not seen through the world";

    // A quad is two triangles, and the scene's triangle is not among them. It blends, so its
    // alpha stands.
    ASSERT_EQ(lines.mTriangles.size(), 6u);
    EXPECT_EQ(lines.mTriangles[0].mPosition, glm::vec3(0.0f, 0.0f, 0.0f));
    EXPECT_EQ(lines.mTriangles[2].mPosition, glm::vec3(1.0f, 1.0f, 0.0f));
    EXPECT_EQ(lines.mTriangles[5].mPosition, glm::vec3(0.0f, 1.0f, 0.0f));
    for (const Rtx::DebugVertex& vertex : lines.mTriangles) {
        EXPECT_EQ(vertex.mColour, glm::vec4(0.5f, 0.5f, 0.5f, 0.25f));
        EXPECT_EQ(vertex.mHidden, 0.0f) << "a face kept a trace where the world hides it";
    }

    // A line that blends keeps its alpha, and fifteen hundredths of it where the world hides it.
    osg::ref_ptr<osg::Geometry> path = drawn(
        { osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f) }, { osg::Vec4f(0.0f, 1.0f, 0.0f, 0.5f) }, GL_LINES
    );
    path->setNodeMask(Mask_Debug);
    path->getOrCreateStateSet()->setMode(GL_BLEND, osg::StateAttribute::ON);
    osg::ref_ptr<osg::Group> paths = new osg::Group;
    paths->addChild(path);
    const Rtx::DebugLines blended = walk.walk(*paths, sView, Rtx::SceneOrigin());
    ASSERT_EQ(blended.mLines.size(), 2u);
    for (const Rtx::DebugVertex& vertex : blended.mLines) {
        EXPECT_EQ(vertex.mColour, glm::vec4(0.0f, 1.0f, 0.0f, 0.5f));
        EXPECT_EQ(vertex.mHidden, 0.15f);
    }

    // And the next walk starts over rather than adding to the last.
    const Rtx::DebugLines again = walk.walk(*root, sView, Rtx::SceneOrigin());
    EXPECT_EQ(again.mLines.size(), 4u);
    EXPECT_EQ(again.mTriangles.size(), 6u);

    // With no debug node under it, a root answers nothing.
    osg::ref_ptr<osg::Group> plain = new osg::Group;
    plain->addChild(scene);
    EXPECT_TRUE(walk.walk(*plain, sView, Rtx::SceneOrigin()).empty());
}

/// **Under `PolygonMode::LINE` a polygon is its edges**, as the collision drawer's shapes
/// draw under `tcb`: a triangle three lines and a quad its four sides with no diagonal,
/// fourteen vertices and no face. A `FILL` stated further down puts faces back, as the
/// rasterizer's state stack does: the quad below it is two triangles again.
/// **A vertex is laid about the frame's origin by its place in the world, the difference taken in
/// doubles.** A line from its node's own nought to (0.5, 0, 0), the node standing at
/// (-966,934.37109375, 94,475.6875, 8,477.25), a 256th short of a float along x where a float steps by a
/// sixteenth. The frame's corner there is -118 and 12 tiles, (-966,656, 98,304), so the ends are
/// (-278.37109375, -3,828.3125, 8,477.25) and half a unit on. Laid in the world's floats and then
/// less the corner they came to -278.375 and -277.875, and about no corner at all the lines stood a
/// hundred and eighteen cells from where the frame drew.
TEST(RtxDebugWalkTest, aVertexIsLaidAboutTheFramesOrigin) {
    const Measures::WorldPosition stands(-966934.37109375, 94475.6875, 8477.25);
    const Rtx::SceneOrigin origin = Rtx::SceneOrigin::nearest(stands);
    ASSERT_EQ(origin.getWorld(), Measures::WorldPosition(-966656.0, 98304.0, 0.0));

    osg::ref_ptr<osg::MatrixTransform> placed
        = new osg::MatrixTransform(osg::Matrix::translate(Convert::toOsg(stands.fromOrigin())));
    placed->setNodeMask(Mask_Debug);
    placed->addChild(drawn(
        { osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(0.5f, 0.0f, 0.0f) }, { osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f) }, GL_LINES
    ));
    osg::ref_ptr<osg::Group> root = new osg::Group;
    root->addChild(placed);

    DebugWalk walk;
    const Rtx::DebugLines lines = walk.walk(*root, sView, origin);
    ASSERT_EQ(lines.mLines.size(), 2u);
    EXPECT_EQ(lines.mLines[0].mPosition, glm::vec3(-278.37109375f, -3828.3125f, 8477.25f));
    EXPECT_EQ(lines.mLines[1].mPosition, glm::vec3(-277.87109375f, -3828.3125f, 8477.25f));

    // The same walk about the world's own corner, as a frame by the origin lays it.
    const Rtx::DebugLines world = walk.walk(*root, sView, Rtx::SceneOrigin());
    EXPECT_EQ(world.mLines[0].mPosition, stands.narrowed());
}

/// **A node that holds still is taken apart once**: its lines first, its triangles after them, under one number and in
/// one place in memory for as long as each walk meets it, and in neither of the frame's own lists. It is laid about
/// the corner nearest it, so a frame about another corner moves it by the whole tiles between: a tile stands at
/// (8,192, 0, 0), its own corner (8,192, 0), and a frame about the world's own corner has it 8,192 along x.
/// Moved, or replaced by its drawer, it is another; not met, it is gone and comes back as another.
TEST(RtxDebugWalkTest, aStillNodeIsTakenApartOnce) {
    const osg::Vec4f red(1.0f, 0.0f, 0.0f, 1.0f);
    const auto makeTile = [&] {
        osg::ref_ptr<osg::Group> tile = new osg::Group;
        tile->setNodeMask(Mask_Debug);
        tile->setDataVariance(osg::Object::STATIC);
        tile->addChild(
            drawn({ osg::Vec3f(), osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f) }, { red }, GL_TRIANGLES)
        );
        tile->addChild(drawn({ osg::Vec3f(), osg::Vec3f(2.0f, 0.0f, 0.0f) }, { red }, GL_LINES));
        return tile;
    };

    osg::ref_ptr<osg::Group> root = new osg::Group;
    osg::ref_ptr<osg::MatrixTransform> placed = new osg::MatrixTransform(osg::Matrix::translate(8192.0, 0.0, 0.0));
    osg::ref_ptr<osg::Group> tile = makeTile();
    placed->addChild(tile);
    root->addChild(placed);
    root->addChild(makeTile());
    osg::ref_ptr<osg::Geometry> loose = drawn({ osg::Vec3f(), osg::Vec3f(3.0f, 0.0f, 0.0f) }, { red }, GL_LINES);
    loose->setNodeMask(Mask_Debug);
    root->addChild(loose);

    DebugWalk walk;
    const Rtx::DebugLines first = walk.walk(*root, sView, Rtx::SceneOrigin());
    EXPECT_EQ(first.mLines.size(), 2u) << "the loose line alone";
    EXPECT_TRUE(first.mTriangles.empty());
    ASSERT_EQ(first.mMeshes.size(), 2u);
    const Rtx::DebugMesh far = first.mMeshes[0];
    const Rtx::DebugMesh near = first.mMeshes[1];
    EXPECT_NE(far.mId, near.mId);
    EXPECT_EQ(far.mAt, glm::vec3(8192.0f, 0.0f, 0.0f));
    EXPECT_EQ(near.mAt, glm::vec3());
    ASSERT_EQ(far.mVertices.size(), 5u);
    EXPECT_EQ(far.mLineCount, 2u);
    EXPECT_EQ(far.mVertices[1].mPosition, glm::vec3(2.0f, 0.0f, 0.0f)) << "the line's end, about its own corner";
    EXPECT_EQ(far.mVertices[4].mPosition, glm::vec3(0.0f, 1.0f, 0.0f)) << "the triangle's last corner";

    const Rtx::DebugLines second
        = walk.walk(*root, sView, Rtx::SceneOrigin::nearest(Measures::WorldPosition(8192.0, 8192.0, 0.0)));
    ASSERT_EQ(second.mMeshes.size(), 2u);
    EXPECT_EQ(second.mMeshes[0].mId, far.mId);
    EXPECT_EQ(second.mMeshes[0].mVertices.data(), far.mVertices.data()) << "taken apart again";
    EXPECT_EQ(second.mMeshes[0].mAt, glm::vec3(0.0f, -8192.0f, 0.0f));
    EXPECT_EQ(second.mMeshes[1].mId, near.mId);
    EXPECT_EQ(second.mMeshes[1].mAt, glm::vec3(-8192.0f, -8192.0f, 0.0f));

    placed->setMatrix(osg::Matrix::translate(8193.0, 0.0, 0.0));
    const Rtx::DebugMesh moved = walk.walk(*root, sView, Rtx::SceneOrigin()).mMeshes[0];
    EXPECT_NE(moved.mId, far.mId);
    ASSERT_EQ(moved.mVertices.size(), 5u);
    EXPECT_EQ(moved.mVertices[1].mPosition, glm::vec3(3.0f, 0.0f, 0.0f));

    placed->replaceChild(tile, makeTile());
    const Rtx::DebugMesh replaced = walk.walk(*root, sView, Rtx::SceneOrigin()).mMeshes[0];
    EXPECT_NE(replaced.mId, moved.mId);

    root->removeChild(placed);
    const Rtx::DebugLines left = walk.walk(*root, sView, Rtx::SceneOrigin());
    ASSERT_EQ(left.mMeshes.size(), 1u);
    EXPECT_EQ(left.mMeshes[0].mId, near.mId);

    root->addChild(placed);
    const Rtx::DebugLines back = walk.walk(*root, sView, Rtx::SceneOrigin());
    ASSERT_EQ(back.mMeshes.size(), 2u);
    EXPECT_NE(back.mMeshes[1].mId, replaced.mId) << "one let go of came back under its old number";
}

TEST(RtxDebugWalkTest, aPolygonUnderLineModeIsItsEdges) {
    osg::ref_ptr<osg::Group> shapes = new osg::Group;
    shapes->setNodeMask(Mask_Debug);
    shapes->getOrCreateStateSet()->setAttributeAndModes(
        new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK, osg::PolygonMode::LINE)
    );

    const osg::Vec4f white(1.0f, 1.0f, 1.0f, 1.0f);
    shapes->addChild(drawn(
        { osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f) }, { white },
        GL_TRIANGLES
    ));
    const std::vector<osg::Vec3f> corners{ osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(1.0f, 0.0f, 1.0f),
        osg::Vec3f(1.0f, 1.0f, 1.0f), osg::Vec3f(0.0f, 1.0f, 1.0f) };
    shapes->addChild(drawn(corners, { white }, GL_QUADS));

    osg::ref_ptr<osg::Geometry> filled = drawn(corners, { white }, GL_QUADS);
    filled->getOrCreateStateSet()->setAttributeAndModes(
        new osg::PolygonMode(osg::PolygonMode::FRONT_AND_BACK, osg::PolygonMode::FILL)
    );
    shapes->addChild(filled);

    DebugWalk walk;
    const Rtx::DebugLines lines = walk.walk(*shapes, sView, Rtx::SceneOrigin());

    ASSERT_EQ(lines.mLines.size(), 14u) << "three edges and four sides";
    EXPECT_EQ(lines.mLines[4].mPosition, glm::vec3(0.0f, 1.0f, 0.0f)) << "the triangle closes";
    EXPECT_EQ(lines.mLines[5].mPosition, glm::vec3(0.0f, 0.0f, 0.0f));
    EXPECT_EQ(lines.mLines[12].mPosition, glm::vec3(0.0f, 1.0f, 1.0f)) << "the quad closes, no diagonal";
    EXPECT_EQ(lines.mLines[13].mPosition, glm::vec3(0.0f, 0.0f, 1.0f));
    EXPECT_EQ(lines.mTriangles.size(), 6u) << "the filled quad, and nothing of the two above it";
}
} // namespace
} // namespace MWRender
