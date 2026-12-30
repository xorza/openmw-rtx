#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include <osg/Matrixd>
#include <osg/NodeVisitor>
#include <osg/ref_ptr>

#include <components/rtx/frame/debuglines.hpp>
#include <components/rtx/scene/sceneorigin.hpp>

namespace osg {
class Drawable;
class Node;
class Transform;
} // namespace osg

namespace MWRender {
/// Reads what the game's debug modes drew this frame off the world root — every
/// `osg::Geometry` under a node of `Mask_Debug` — into the flat lists the ray tracer's line pass
/// draws. Primitives are taken apart into lines and triangles by the world transform in force at
/// the drawable, with the colour the drawer painted; points are not drawn, having no size here.
///
/// **Culled by the view's own mask, as the rasterizer culls them**, so debug geometry hung under
/// a class the view hides goes with it: the cell borders stand under a `Mask_Terrain` group, and
/// `tws` takes them with the ground. Less `Mask_Scene`, which holds no debug node and which a
/// walk each frame would otherwise enter whole. The mirror's walk never enters `Mask_Debug`.
///
/// **The polygon mode and the blend mode along the path are kept**, as the rasterizer's state
/// stack keeps them: under `PolygonMode::LINE`, which the collision drawer and the cell borders
/// set, a triangle or a quad is its edges and not a face; and where nothing turns `GL_BLEND`
/// on, a colour's alpha is not read — the cell borders paint their yellow at an alpha of
/// nought, and only the navmesh and the actors' paths blend. A line that blends keeps a faint trace where the
/// world hides it, and a face does not.
///
/// **A node whose data variance is `STATIC` is taken apart once**, with all that stands under it, and handed over by
/// number until a walk does not meet it: a town's navmesh is hundreds of tiles that change one at a time. Its drawer
/// replaces the node where what it draws changes. One that moved is taken apart again.
///
/// The lists live across frames and are refilled: a walk allocates nothing after the busiest
/// frame so far, but for what arrives.
class DebugWalk : public osg::NodeVisitor {
public:
    DebugWalk();

    /// Walks `root` under the view mask `view` and answers what stands under its debug nodes, laid about
    /// `origin`, the frame's, as everything the frame draws is. Empty on every frame no mode is on, at the
    /// cost of visiting the root's own children and entering few.
    Rtx::DebugLines walk(osg::Node& root, std::uint32_t view, const Rtx::SceneOrigin& origin);

    void apply(osg::Node& node) override;
    void apply(osg::Transform& transform) override;
    void apply(osg::Drawable& drawable) override;

    /// What the state sets along the path leave in force where the walk stands.
    struct Drawn {
        /// Whether a polygon is drawn as its edges.
        bool mEdges = false;

        /// Whether a colour's alpha blends it over the picture.
        bool mBlends = false;

        bool operator==(const Drawn&) const = default;
    };

private:
    /// What `stateSet` states of the two, over what is above where it leaves either alone.
    void take(const osg::StateSet* stateSet);

    /// Takes what `node` states into what is in force: its state set, and its mask.
    void enter(const osg::Node& node);

    /// What stands under `node`, whether the walk goes through it or knows it.
    void descend(osg::Node& node);

    /// A node that holds still, taken apart.
    struct Still {
        /// Held, so that the address it is known by is no other node's.
        osg::ref_ptr<const osg::Node> mNode;
        std::uint64_t mId = 0;

        /// What was in force above it when it was taken apart.
        osg::Matrixd mWhere;
        Drawn mDrawn;

        /// What its vertices are laid about: the corner nearest it.
        Rtx::SceneOrigin mOrigin;
        std::vector<Rtx::DebugVertex> mVertices;
        std::uint32_t mLineCount = 0;

        /// The last walk that met it.
        std::uint64_t mMetAt = 0;
    };

    /// Takes `node` apart into `still`.
    void takeApart(osg::Node& node, Still& still);

    Drawn mDrawn;

    /// Whether the walk stands under a node of `Mask_Debug` alone, where what is drawn is a
    /// debug mode's.
    bool mUnderDebug = false;

    /// The transform in force at the node being applied, world from local: in doubles, since a vertex is
    /// laid about the origin by its place in the world.
    osg::Matrixd mHere;

    /// What the vertices being read are laid about, and where they go: the frame's, or a still node's.
    Rtx::SceneOrigin mOrigin;
    std::vector<Rtx::DebugVertex>* mIntoLines = nullptr;
    std::vector<Rtx::DebugVertex>* mIntoTriangles = nullptr;

    std::vector<Rtx::DebugVertex> mLines;
    std::vector<Rtx::DebugVertex> mTriangles;
    std::vector<Rtx::DebugMesh> mMeshes;

    std::unordered_map<const osg::Node*, Still> mStill;

    /// How many walks were made, and how many nodes were ever taken apart, which numbers them.
    std::uint64_t mWalks = 0;
    std::uint64_t mTakenApart = 0;
};
} // namespace MWRender
