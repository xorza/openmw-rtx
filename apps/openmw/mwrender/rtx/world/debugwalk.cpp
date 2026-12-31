#include "debugwalk.hpp"

#include <cstddef>
#include <cstdint>

#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <osg/Array>
#include <osg/Drawable>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Matrix>
#include <osg/Matrixd>
#include <osg/Node>
#include <osg/PolygonMode>
#include <osg/PrimitiveSet>
#include <osg/StateSet>
#include <osg/TemplatePrimitiveIndexFunctor>
#include <osg/Transform>
#include <osg/Vec3d>
#include <osg/ref_ptr>

#include <apps/openmw/mwrender/vismask.hpp>
#include <components/convert/convert.hpp>
#include <components/measures/worldposition.hpp>

namespace MWRender {
namespace {
/// The part of a blended line's alpha left where the world hides it.
constexpr float sHiddenLine = 0.15f;

/// The colour a vertex was painted, off whichever array and binding the drawer used.
class Painted {
public:
    explicit Painted(const osg::Geometry& geometry)
        : mFour(dynamic_cast<const osg::Vec4Array*>(geometry.getColorArray()))
        , mThree(dynamic_cast<const osg::Vec3Array*>(geometry.getColorArray()))
        , mPerVertex(
              geometry.getColorArray() != nullptr
              && geometry.getColorArray()->getBinding() == osg::Array::BIND_PER_VERTEX
          ) {}

    glm::vec4 at(const std::size_t vertex) const {
        const std::size_t index = mPerVertex ? vertex : 0;
        if (mFour != nullptr && index < mFour->size()) {
            return Convert::toGlm((*mFour)[index]);
        }
        if (mThree != nullptr && index < mThree->size()) {
            return glm::vec4(Convert::toGlm((*mThree)[index]), 1.0f);
        }

        return glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
    }

private:
    const osg::Vec4Array* mFour;
    const osg::Vec3Array* mThree;
    bool mPerVertex;
};

/// What `osg::TemplatePrimitiveIndexFunctor` hands each primitive to: a line's two corners
/// or a triangle's three, as indices into the drawable's arrays. A quad is two triangles,
/// and a point is answered with nothing. Pointers and not references, because the functor
/// builds its base by default and is told what to read afterwards.
struct Taker {
    const osg::Vec3Array* mPositions = nullptr;
    const Painted* mPainted = nullptr;
    const osg::Matrixd* mHere = nullptr;
    Rtx::SceneOrigin mOrigin;
    std::vector<Rtx::DebugVertex>* mLines = nullptr;
    std::vector<Rtx::DebugVertex>* mTriangles = nullptr;

    DebugWalk::Drawn mDrawn;

    Rtx::DebugVertex vertexAt(const std::uint32_t index) const {
        glm::vec4 colour = mPainted->at(index);
        if (!mDrawn.mBlends) {
            colour.a = 1.0f;
        }

        return Rtx::DebugVertex{
            .mPosition
            = mOrigin.about(Measures::WorldPosition(Convert::toGlm(osg::Vec3d((*mPositions)[index]) * *mHere))),
            .mColour = colour,
        };
    }

    void operator()(std::uint32_t) const {}

    void operator()(const std::uint32_t a, const std::uint32_t b) const {
        for (const std::uint32_t end : { a, b }) {
            Rtx::DebugVertex vertex = vertexAt(end);
            vertex.mHidden = mDrawn.mBlends ? sHiddenLine : 0.0f;
            mLines->push_back(vertex);
        }
    }

    void operator()(const std::uint32_t a, const std::uint32_t b, const std::uint32_t c) const {
        if (mDrawn.mEdges) {
            (*this)(a, b);
            (*this)(b, c);
            (*this)(c, a);
            return;
        }

        mTriangles->push_back(vertexAt(a));
        mTriangles->push_back(vertexAt(b));
        mTriangles->push_back(vertexAt(c));
    }

    /// A quad as its outline under `LINE`, as OpenGL draws one, and no diagonal.
    void operator()(const std::uint32_t a, const std::uint32_t b, const std::uint32_t c, const std::uint32_t d) const {
        if (mDrawn.mEdges) {
            (*this)(a, b);
            (*this)(b, c);
            (*this)(c, d);
            (*this)(d, a);
            return;
        }

        (*this)(a, b, c);
        (*this)(a, c, d);
    }
};
} // namespace

DebugWalk::DebugWalk()
    : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN) {}

Rtx::DebugLines DebugWalk::walk(osg::Node& root, const std::uint32_t view, const Rtx::SceneOrigin& origin) {
    setTraversalMask(view & ~Mask_Scene);
    mLines.clear();
    mTriangles.clear();
    mMeshes.clear();
    mHere.makeIdentity();
    mOrigin = origin;
    mIntoLines = &mLines;
    mIntoTriangles = &mTriangles;
    mDrawn = {};
    mUnderDebug = false;
    ++mWalks;

    root.accept(*this);

    std::erase_if(mStill, [this](const auto& entry) { return entry.second.mMetAt != mWalks; });

    return Rtx::DebugLines{ .mLines = mLines, .mTriangles = mTriangles, .mMeshes = mMeshes };
}

void DebugWalk::take(const osg::StateSet* stateSet) {
    if (stateSet == nullptr) {
        return;
    }

    const auto* mode = dynamic_cast<const osg::PolygonMode*>(stateSet->getAttribute(osg::StateAttribute::POLYGONMODE));
    if (mode != nullptr) {
        mDrawn.mEdges = mode->getMode(osg::PolygonMode::FRONT) == osg::PolygonMode::LINE;
    }

    const osg::StateAttribute::GLModeValue blend = stateSet->getMode(GL_BLEND);
    if (blend != osg::StateAttribute::INHERIT) {
        mDrawn.mBlends = (blend & osg::StateAttribute::ON) != 0;
    }
}

void DebugWalk::apply(osg::Node& node) {
    const Drawn above = mDrawn;
    const bool underAbove = mUnderDebug;
    enter(node);
    descend(node);
    mDrawn = above;
    mUnderDebug = underAbove;
}

void DebugWalk::enter(const osg::Node& node) {
    take(node.getStateSet());
    // A node of `Mask_Debug` and no other bit: one whose mask is left at its all-ones default
    // carries the bit too, as every group of the world does.
    mUnderDebug = mUnderDebug || (node.getNodeMask() & ~Mask_Debug) == 0;
}

void DebugWalk::descend(osg::Node& node) {
    const bool within = mIntoLines != &mLines;
    if (!mUnderDebug || within || node.getDataVariance() != osg::Object::STATIC) {
        traverse(node);
        return;
    }

    Still& still = mStill[&node];
    if (still.mNode == nullptr || still.mWhere != mHere || still.mDrawn != mDrawn) {
        takeApart(node, still);
    }
    still.mMetAt = mWalks;

    if (!still.mVertices.empty()) {
        mMeshes.push_back(
            Rtx::DebugMesh{
                .mId = still.mId,
                .mAt = mOrigin.about(still.mOrigin.getWorld()),
                .mVertices = still.mVertices,
                .mLineCount = still.mLineCount,
            }
        );
    }
}

void DebugWalk::takeApart(osg::Node& node, Still& still) {
    const Rtx::SceneOrigin frame = mOrigin;
    const osg::Vec3d middle = osg::Vec3d(node.getBound().center()) * mHere;

    still.mNode = &node;
    still.mId = ++mTakenApart;
    still.mWhere = mHere;
    still.mDrawn = mDrawn;
    still.mOrigin = Rtx::SceneOrigin::nearest(Measures::WorldPosition(Convert::toGlm(middle)));
    still.mVertices.clear();

    std::vector<Rtx::DebugVertex> triangles;
    mOrigin = still.mOrigin;
    mIntoLines = &still.mVertices;
    mIntoTriangles = &triangles;
    traverse(node);
    mOrigin = frame;
    mIntoLines = &mLines;
    mIntoTriangles = &mTriangles;

    still.mLineCount = static_cast<std::uint32_t>(still.mVertices.size());
    still.mVertices.insert(still.mVertices.end(), triangles.begin(), triangles.end());
}

void DebugWalk::apply(osg::Transform& transform) {
    const osg::Matrixd above = mHere;
    const Drawn drawnAbove = mDrawn;
    const bool underAbove = mUnderDebug;
    enter(transform);

    // Through the graph's own precision, as `computeLocalToWorldMatrix` takes it: `osg::Matrix` is double
    // on this box and single on a distribution's OSG.
    osg::Matrix here(mHere);
    transform.computeLocalToWorldMatrix(here, this);
    mHere = osg::Matrixd(here);

    descend(transform);
    mHere = above;
    mDrawn = drawnAbove;
    mUnderDebug = underAbove;
}

void DebugWalk::apply(osg::Drawable& drawable) {
    const osg::Geometry* const geometry = drawable.asGeometry();
    if (geometry == nullptr) {
        return;
    }

    const auto* const positions = dynamic_cast<const osg::Vec3Array*>(geometry->getVertexArray());
    if (positions == nullptr) {
        return;
    }

    const Drawn above = mDrawn;
    const bool underAbove = mUnderDebug;
    enter(drawable);
    if (!mUnderDebug) {
        mDrawn = above;
        mUnderDebug = underAbove;
        return;
    }

    const Painted painted(*geometry);
    osg::TemplatePrimitiveIndexFunctor<Taker> taker;
    taker.mDrawn = mDrawn;
    taker.mPositions = positions;
    taker.mPainted = &painted;
    taker.mHere = &mHere;
    taker.mOrigin = mOrigin;
    taker.mLines = mIntoLines;
    taker.mTriangles = mIntoTriangles;

    for (const osg::ref_ptr<osg::PrimitiveSet>& primitives : geometry->getPrimitiveSetList()) {
        primitives->accept(taker);
    }

    mDrawn = above;
    mUnderDebug = underAbove;
}
} // namespace MWRender
