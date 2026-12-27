#pragma once

#include <span>

#include <components/rtx/containers/runs.hpp>

namespace osg
{
    class StateSet;
}

namespace Rtx
{
    class ChainKeys;
    struct SurfaceDescription;

    /// How much of an actor there is at a point of a chain, as the rasterizer's state stack resolves
    /// its two uniforms: each replaced by the nearest state set that states it, and a fragment
    /// multiplied by `alpha * actorFade`.
    struct Fade
    {
        /// What a placement here is faded by: the actor's `alpha * actorFade` where the actor's
        /// root is the nearest to state an `alpha`, and its `actorFade` alone under a nearer state
        /// set that states its own — a VFX root, an `NiAlphaController` — whose `alpha` the
        /// material reads.
        float mPlacement = 1.0f;

        /// The nearest `actorFade`, which a nearer `alpha` leaves in force.
        float mActor = 1.0f;
    };

    /// One state set in the chain that shades a drawable, nearest it last. Not simply a node's own,
    /// because OpenMW animates shading with a `SceneUtil::StateSetUpdater`'s state set that belongs
    /// to the traversal.
    struct Shading
    {
        /// What controllers make of a link: nothing, of nearly every state set.
        struct Controlled
        {
            /// Whether the state set is the mirror's copy, which a controller rewrites (`mAnimated`): never a
            /// template's, whose clock is nobody's to run.
            bool mRewritten = false;

            /// `mFlipbooks`.
            Run mFlipbooks{};
        };

        const osg::StateSet* mStateSet = nullptr;

        /// How much of an actor there is at this point of the chain, resolved as the chain is built
        /// rather than per drawable, which would ask each state set for two uniforms by a string
        /// made on the spot.
        Fade mFade;

        /// Whether a controller rewrote this since the last frame, so `MaterialResolver::resolve`
        /// reads a known state set again instead of handing back the slot it already has.
        bool mAnimated = false;

        /// The flipbooks this link's controllers turn its textures through, a run of the list the walk that built the
        /// chain keeps (`StateSetAnimator::animate`, `TemplateWalk`): empty for nearly every link.
        Run mFlipbooks{};

        /// Whether this state set or any above it is a controller's, resolved as the chain is built the way `mFade` is.
        ///
        /// **What stands under a controller is animated by it.** `SceneUtil::addEnchantedGlow` hangs its sheet on an
        /// instance's root, above the shape the sheet is read into, and that shape's own state set is shared by every
        /// instance of the model, so a material keyed on it would stand for the enchanted sword and the plain one
        /// beside it at once. `StateSetAnimator::animate` is what this is asked for.
        bool mAnimatedThrough = false;

        /// Whether the front is the face wound clockwise here, the nearest `osg::FrontFace` on the
        /// chain unless one above it overrides, as the rasterizer's state stack resolves it.
        /// `MeshInstance::mClockwise` says why it is the placement's and not the material's.
        bool mClockwise = false;

        /// Whether an `osg::FrontFace` above stated `OVERRIDE`, which only a `PROTECTED` one below
        /// may change.
        bool mClockwiseLocked = false;

        /// Whether the front faces are drawn as lines or points here, the nearest `osg::PolygonMode` on the chain
        /// unless one above it overrides: a wireframe `NiWireframeProperty` states it. A placement's and not a
        /// material's, as the winding is, because it says whether there are faces for a ray to meet.
        bool mLines = false;

        /// Whether an `osg::PolygonMode` above stated `OVERRIDE`, which only a `PROTECTED` one below may change.
        bool mLinesLocked = false;

        /// Whether this state set holds anything `describeStateSet` reads (`describesAnything`):
        /// what a key is made of, and what a reading keeps for the frame to key it by
        /// (`MaterialResolver::chainOf`).
        bool mStates = false;

        /// What a material read off the chain down to here is held under (`ChainKeys`): the state
        /// sets on it that state anything, as one identity. Null where none does yet, and on a
        /// chain no walk keys (`under`).
        const osg::StateSet* mMaterialKey = nullptr;

        /// The link `stateSet` makes at the near end of `chain`: its fade resolved through the link above it, whether
        /// it or anything above it is a controller's, whether it states anything, and the chain's material key, which
        /// `keys` holds where it takes more than one link. The one construction of a link, so a field added here is set
        /// by every walk that builds a chain.
        ///
        /// @param keys null for a walk that keys no material itself: the cell ring's reader, whose readings the frame
        ///        keys as it adopts them.
        static Shading under(std::span<const Shading> chain, const osg::StateSet& stateSet,
            const Controlled& controlled, ChainKeys* keys);

        /// What a material read off the chain down to here is held under: `mMaterialKey`, or this
        /// link's own state set where nothing on the chain states anything, which keys the
        /// undescribed surface.
        const osg::StateSet* materialKey() const { return mMaterialKey != nullptr ? mMaterialKey : mStateSet; }
    };

    /// Whether a controller's state set stands anywhere on `shading` — `Shading::mAnimatedThrough`
    /// at the near end, which is that question resolved as the chain was built rather than asked of
    /// each link. What a material keyed on the near end has to know, and what says a sprite's
    /// reading is this frame's rather than the one held.
    inline bool animatedThrough(std::span<const Shading> shading)
    {
        return !shading.empty() && shading.back().mAnimatedThrough;
    }

    /// Whether a placement shown through `shading` shows the face wound clockwise — `Shading::mClockwise` at the near
    /// end. The one maker of the placement's winding, which the frame's walk and the cell ring's reader both ask, so a
    /// static the ring stands in the distance shows the face it shows once its cell loads (`MeshInstance::mClockwise`).
    inline bool clockwiseThrough(std::span<const Shading> shading)
    {
        return !shading.empty() && shading.back().mClockwise;
    }

    /// Whether a placement shown through `shading` draws its faces as lines or points — `Shading::mLines` at the near
    /// end, which both walks ask before a mesh, so the frame's and the cell ring's leave the same drawables out.
    inline bool linesThrough(std::span<const Shading> shading)
    {
        return !shading.empty() && shading.back().mLines;
    }

    /// What the content said this surface is, folded out of the chain of state sets in force at it,
    /// root first and nearest last, which is how OpenGL resolves the same chain — a parent's
    /// `OVERRIDE` included, through one `SurfaceLocks` carried down it. False where no state set
    /// on the chain carried a material or a texture — the sky, the water, a debug line — and
    /// `material` is then the defaults.
    bool describeSurface(std::span<const Shading> shading, SurfaceDescription& material);

    /// How much of an actor there is under `stateSet`, `inherited` from above it: the pair of
    /// uniforms `MWRender::TransparencyUpdater` writes sets both, and an `alpha` alone replaces the
    /// actor's, which the material then reads (`describeStateSet`), and keeps its `actorFade`.
    Fade fadeThrough(const osg::StateSet& stateSet, const Fade& inherited);

    /// Whether `stateSet` sends everything under it into the rasterizer's distortion buffer alone
    /// (`SceneUtil::setupDistortion`): a heat haze or a portal, which bends the picture behind it
    /// and whose own colour never reaches the frame, and with the shader chain off draws nothing at
    /// all. Neither walk traces it.
    bool drawsIntoDistortion(const osg::StateSet& stateSet);
}
