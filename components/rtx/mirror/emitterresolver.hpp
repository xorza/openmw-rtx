#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <osg/Drawable>
#include <osg/Image>
#include <osg/Matrixf>
#include <osg/StateSet>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sprite.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/scene/texturetable.hpp>

#include "mirroridentity.hpp"
#include "mirrorpass.hpp"
#include "released.hpp"

namespace osg
{
    class Image;
}

namespace osgParticle
{
    class ParticleSystem;
}

namespace Rtx
{
    struct Glow;
    struct ThreadContent;
    struct ImageFacts;
    struct Shading;

    /// Turns the particle systems a walk met into the scene's sprites: a run of discs the trace
    /// composites against the primary ray, resolved apart from the meshes because a particle
    /// system carries no triangles. The engine's own simulation, read where it stands, because a
    /// second implementation of `NiParticleSystemController` is free to disagree with the game's.
    class EmitterResolver
    {
    public:
        /// @param pass the walk in progress: its sweep stamp and its counts, read at every call. Borrowed, so that the
        ///        mirror and everything resolving into it cannot come to hold two answers.
        /// @param thread the thread's content, whose image facts are shared with the materials, because a flame's
        ///        texture is a sheet's too and one file is read once.
        EmitterResolver(SceneDesc& scene, const MirrorPass& pass, ThreadContent& thread)
            : mScene(scene)
            , mPass(pass)
            , mThread(thread)
        {
        }

        /// Gives back every hold an entry of the map took, so a scene that outlives this holds
        /// nothing of it. The scene outlives it by the reference this keeps.
        ~EmitterResolver();

        EmitterResolver(const EmitterResolver&) = delete;
        EmitterResolver& operator=(const EmitterResolver&) = delete;

        /// Forgets what a walk that threw left noted and never placed, ahead of the next walk: its
        /// places and its effects belong to a walk that is over, and an effect index into a list
        /// the next walk refilled reads past its end.
        void begin() { mPending.clear(); }

        /// Notes one system the walk met, to be read when the walk is over.
        ///
        /// @param glow which effect the system stood under, as an index into what `flush` is
        ///        handed, or nothing for a system outside every effect.
        /// @param firstPerson whether the system stands on the arms. `EMITTER_FIRST_PERSON`.
        void add(const osgParticle::ParticleSystem& particles, std::span<const Shading> shading,
            const osg::Matrixf& place, std::optional<std::size_t> glow, bool firstPerson);

        /// Reads every system noted, now that everything in the graph has been stepped, adding
        /// what each one under an effect radiates to that effect's glow in `glows`.
        void flush(std::span<Glow> glows);

        /// Lets go of the textures of every system this epoch did not meet; the system, its image
        /// and its key go to `released`, with what a system described again stopped holding since
        /// the last sweep (`mLetGo`). How many chain keys went: one a system that went, and one a
        /// system described under another.
        std::uint32_t retire(Released& released);

        /// Reserves the identity map once, so no frame rehashes it. `SceneExtractor` states the
        /// budget.
        void reserve(std::size_t emitters) { mHeld.reserve(emitters); }

        /// `Kept::getPastRoom`, of the emitters.
        std::uint32_t countPastRoom() const { return mHeld.getPastRoom(); }

    private:
        /// What one particle system draws with, read off its state-set chain once and kept: the entry's hold on its
        /// sprite texture and on the bake of that texture's alpha its sprites are lit by, how they composite, and the
        /// image itself. Read again only where a link of the chain animates, because nothing else can change what a
        /// system draws with.
        struct HeldSprite
        {
            ReadingHold mSlot;
            ReadingHold mLighting;
            Reach mReach;

            /// How the system's sprites composite: one that adds is light and must not be lit.
            BlendKind mBlend = BlendKind::Over;

            /// What the sprites' colour and alpha are read off, which is the material's vertex mode: under `Tint` the
            /// particle's own colour and its two alpha ramps, as `osgParticle` hands them to the vertex; under anything
            /// else the material's diffuse and its opacity, with the particle's ignored, as the rasterizer's
            /// `getDiffuseColor` reads under `None`.
            VertexColour mVertexColour = VertexColour::None;
            osg::Vec3f mDiffuseColour{ 1.0f, 1.0f, 1.0f };
            float mOpacity = 1.0f;

            /// The image the sprites are drawn with, or null for a system nothing described a
            /// sprite for, which draws nothing and is refused, and for one whose surface names no
            /// image (`mUntextured`). What a rewrite is told apart by, and what the census names
            /// once per emitter.
            osg::ref_ptr<const osg::Image> mSprite;

            /// The material key of the chain the sprite was last described off, held so its
            /// address stays this chain's: a state set swapped above the system with no controller
            /// to say so is a new key, and described again.
            osg::ref_ptr<const osg::StateSet> mKey;

            /// Whether the system's surface names no image: drawn with the white texel, coloured
            /// by its particles, as the rasterizer draws an untextured particle system.
            bool mUntextured = false;

            /// How the image is addressed past its edges, which is part of the slot it takes.
            TextureWrap mWrap = TextureWrap::Repeat;

            /// Whether the table refused the image a slot, which is asked again once it makes room.
            RefusedTakes mRefused;

            /// That image's facts, or null until an effect's glow asks for its mean: found then and
            /// kept, because a header carries its facts and `ImageFactCache` keeps a named file's for as
            /// long as its thread runs, and every image here is a named file. Nulled with `mSprite`.
            const ImageFacts* mFacts = nullptr;
        };

        /// An emitter the walk met, waiting for the walk to finish before its particles are read.
        struct Pending
        {
            const osgParticle::ParticleSystem* mParticles;
            osg::Matrixf mPlace;

            /// Whether its sprites fall from the sky, which is the walk's word and not the system's.
            bool mFalls;

            /// The effect it stood under, or nothing.
            std::optional<std::size_t> mGlow;

            /// What its sprites are faded by, as a placement there is — `Fade::mPlacement`.
            float mFade = 1.0f;

            /// Whether it stands on the arms — `EmitterResolver::add`.
            bool mFirstPerson = false;
        };

        /// Reads what `particles` draws with off its chain into `held`, taking the scene's slots for
        /// an image it did not hold and giving back the ones for an image it no longer wears. A
        /// system left with no sprite to draw is refused here, where that is decided.
        void describeSprite(
            const osgParticle::ParticleSystem& particles, HeldSprite& held, std::span<const Shading> shading);

        /// Takes the slot `held`'s sprite is drawn out of, and the bake of it, where the table has
        /// room — or where a refusal stood and the table has made room since.
        void takeSprite(const osgParticle::ParticleSystem& particles, HeldSprite& held);

        /// Takes the bake of `held`'s sprite, which stands in its slot, on the same terms: a bake the
        /// table refused is asked again once it makes room, and the sprite is lit flat until then.
        void takeLighting(HeldSprite& held);

        /// The two takes a sprite makes, as `RefusedTakes` bits.
        static constexpr std::uint16_t sSpriteTake = 1;
        static constexpr std::uint16_t sLightingTake = 2;

        /// Gives back the slots `held` took, where it took any.
        void releaseSprite(HeldSprite& held);

        /// Reads one noted system into the scene, and into its effect's glow where it stood under
        /// one.
        void placeSprites(const Pending& pending, std::span<Glow> glows);

        SceneDesc& mScene;
        const MirrorPass& mPass;
        ThreadContent& mThread;

        /// Which textures each particle system draws with. This entry is the reference: a sprite's
        /// texture hangs off no material, so the scene holds it from first meeting until the sweep
        /// loses the emitter.
        Identity<const osg::Drawable, HeldSprite> mHeld{ mPass };

        /// Refilled per emitter and never freed: a cell's plumes are hundreds of discs apiece.
        std::vector<Sprite> mSpriteScratch;

        /// Noted now and read when the walk is over. Whether a system has been integrated this
        /// frame depends on where its `ParticleSystemUpdater` sits among its siblings — above it in
        /// everything `NifOsg` builds, but that is the content's promise and not this walk's.
        /// Reading after the walk has settled is what makes the question stop existing.
        std::vector<Pending> mPending;

        /// **What a system described again stopped holding, kept for the sweep** (`retire`): the key of the chain
        /// it stood under and the image it drew with. Dropped where the walk stands, the last hold on a state set
        /// its node had let go of ended it on the frame's thread. One of each at the most for each system noted since
        /// the last sweep.
        Released mLetGo;

        /// The keys among them, which tell the sweep a key went: the pair the keys' table made for one is held by
        /// nothing once its emitter is keyed by another.
        std::uint32_t mKeysLetGo = 0;
    };
}
