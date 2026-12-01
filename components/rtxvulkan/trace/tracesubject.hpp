#pragma once

#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/shaders/visibility.h>

namespace Rtx
{
    class Buffer;
    class DeviceScene;
    class TraceMedia;

    /// What one trace is of and where its results go but for the chain's own images: the scene
    /// and the media, and the census and glare counts it sums into. The same for a frame and a
    /// picture inside the interface but for what it is described from (`subjectOf`).
    struct TraceSubject
    {
        /// What the rays meet, at the copy of its tables the scene's last placement wrote: the
        /// structure, the tables a hit reads through the frame block, and the texture array. Read
        /// where it is used, so no two launches of a trace can be handed two copies of it.
        const DeviceScene& mScene;

        /// What every trace reads beside its scene: the sea, the wake in it and the fog's field. One
        /// for everything traced.
        const TraceMedia& mMedia;

        /// What the trace sums its census into: the frame's own, or for a picture inside the
        /// interface one nothing reads — bound because the shader writes it regardless.
        const Buffer& mCounts;

        /// The two counts the eye's launch adds to: the frame's, `SunGlarePass::getCounts`, or
        /// for a picture inside the interface its own that nothing reads, as with the census.
        const Buffer& mSunGlare;

        /// Whether this camera draws sprites. One that draws none still bins its tiles, with no
        /// sprite in them, so each learns which media and additive surfaces a ray through it can
        /// meet (`TraceChain::record`).
        bool mDrawsSprites = true;

        /// Whether this trace has a sea: a water surface in the scene the eye can meet, or a level
        /// the camera can be under, which a cell with no surface can still submerge the eye in.
        /// The one answer the synthesis, the ripple step and `HAS_SEA` all read, so the kernel
        /// never samples tiles that nothing wrote this frame.
        bool mSea = false;

        /// Whether the scene places a material that wears a map (`InstanceCounts::mMapped`), which
        /// is the only way a surface comes to have a lobe. The one answer `HAS_MAPS` and the glossy
        /// filter both read, so the filter runs over every frame whose kernel can reflect.
        bool mMapped = false;

        /// Whether the scene places a material whose relief spans more than one height
        /// (`InstanceCounts::mRelief`): what `HAS_RELIEF` reads.
        bool mRelief = false;

        /// Whether the scene places an instance the eye sees through as a layer
        /// (`InstanceCounts::mSeenThrough`), whose layers past the layers' own rays read the air's seeing
        /// (`Shaders::AIR_LIGHTS`).
        bool mSeenThrough = false;

        /// Whether the scene holds a lamp, which the shadow denoiser reads: a lamp's light is one
        /// of the two it shadows, the sky's source the other.
        bool mLamps = false;
    };

    /// What a subject is described from: the scene, at the copy its last placement wrote, and the media; the
    /// camera that looks and how the frame is sampled; and the two counts its launches sum into.
    struct SubjectParts
    {
        const DeviceScene& mScene;
        const TraceMedia& mMedia;
        const Shaders::VisibilityConstants& mCamera;

        /// Whether the frame marches a relief (`SamplingSwitches::mRelief`).
        const SamplingSwitches& mSampling;

        /// The census the launches sum into.
        const Buffer& mCounts;

        /// The counts the eye's launch adds to: the fader's for a frame, `DisplayChain::getGlareCounts`.
        const Buffer& mSunGlare;
    };

    /// What a trace of `parts` reads and what its launches bind beside it, but for the chain's own images, which
    /// `TraceChain::record` names. One description for a frame and for a picture inside the interface.
    TraceSubject subjectOf(const SubjectParts& parts);
}
