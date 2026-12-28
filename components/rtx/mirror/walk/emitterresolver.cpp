#include "emitterresolver.hpp"

#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osgParticle/Particle>
#include <osgParticle/ParticleSystem>

#include <components/crashcatcher/crash.hpp>
#include <components/misc/result.hpp>
#include <components/rtx/common/finite.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/reading/lightbuilder.hpp>
#include <components/rtx/mirror/reading/shading.hpp>
#include <components/rtx/mirror/reading/surfacedescription.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/refusals.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sprite.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/scene.h>
#include <components/sceneutil/embeddedimage.hpp>

namespace Rtx
{
    namespace
    {
        /// `axis` turned by the rotation one particle carries, composed the way `osgParticle`
        /// composes it — `Matrix::makeRotate(angle.x, X, angle.y, Y, angle.z, Z)` — so a raindrop
        /// leans into the wind exactly as the rasterizer leans it.
        osg::Vec3f leant(const osg::Vec3f& axis, const osg::Vec3f& angle)
        {
            if (angle == osg::Vec3f())
                return axis;

            osg::Matrixf turn;
            turn.makeRotate(angle.x(), osg::Vec3f(1.0f, 0.0f, 0.0f), angle.y(), osg::Vec3f(0.0f, 1.0f, 0.0f), angle.z(),
                osg::Vec3f(0.0f, 0.0f, 1.0f));

            return axis * turn;
        }

        /// The image `shading` draws a system's sprites with, described into `described`: null for
        /// a surface that names none, which draws untextured, or why it names one this cannot draw —
        /// a system the game draws and this renderer leaves out.
        Result<const osg::Image*, std::string_view> readSprite(
            std::span<const Shading> shading, SurfaceDescription& described)
        {
            // **Nothing describing the surface is OpenGL's own state**: no texture and no material,
            // so each particle is drawn in its own colour.
            if (!describeSurface(shading, described))
            {
                described.mVertexColour = VertexColour::Tint;
                return nullptr;
            }

            const osg::Image* sprite = described.getTextureUse(SurfaceMap::Diffuse).get();
            if (sprite == nullptr)
                return sprite;

            if (SceneUtil::EmbeddedImage::nameOf(*sprite).empty())
                return Err{ "its image is neither a file nor a model's own stamped image" };

            return sprite;
        }
    }

    void EmitterResolver::describeSprite(
        const osgParticle::ParticleSystem& particles, HeldSprite& held, const std::span<const Shading> shading)
    {
        // One question, because a particle's whole silhouette is its texture's alpha and an emitter
        // this cannot name a sprite for draws nothing.
        SurfaceDescription described;
        const TextureUse& use = described.getTextureUse(SurfaceMap::Diffuse);
        const Result<const osg::Image*, std::string_view> read = readSprite(shading, described);
        if (!read.isOk())
            mScene.refusals().refuse(Refused::Emitter, particles.getName(), read.error());
        const TextureUse sprite = read.isOk() && read.value() != nullptr ? use : TextureUse{};

        held.mUntextured = read.isOk() && read.value() == nullptr;
        held.mBlend = described.mBlend;
        held.mVertexColour = described.mVertexColour;
        held.mDiffuseColour = decodeColour(described.mDiffuseColour);
        held.mOpacity = described.mOpacity;
        if (sprite == held.mSprite)
            return;

        // The image or its wrap changed under a controller, which no shipped system does but a chain that
        // animates may: the slots for the old one go back and the new one's are taken. Unnamed
        // in between, or `retire` would give a slot back twice for a system that lost its sprite.
        releaseSprite(held);
        mLetGo.keep(held.mSprite.mImage);
        held.mSprite = sprite;
        held.mFacts = nullptr;
        held.mRefused = RefusedTakes();
        if (sprite.get() != nullptr)
            takeSprite(particles, held);
    }

    void EmitterResolver::takeSprite(const osgParticle::ParticleSystem& particles, HeldSprite& held)
    {
        const std::uint64_t room = mScene.textures().getRoomMade();
        if (held.mRefused.stands(sSpriteTake, room))
            return;

        // Held, because nothing else can name them. An emitter is a placement and is thrown
        // away every frame, so this entry is the only lasting thing that says the sprite is in
        // use; the scene frees the slots when the sweep lets go of them.
        held.mSlot = mScene.takeReading(mThread.pathOf(*held.mSprite.get()), *held.mSprite.get(), held.mSprite.mWrap);
        if (held.mSlot.empty())
        {
            held.mRefused.refuse(sSpriteTake, room);
            mScene.refusals().refuse(
                Refused::Emitter, particles.getName(), "the texture array has no room for its image");
            return;
        }

        takeLighting(held);
    }

    void EmitterResolver::takeLighting(HeldSprite& held)
    {
        const std::uint64_t room = mScene.textures().getRoomMade();
        if (held.mRefused.stands(sLightingTake, room))
            return;

        // The bake is keyed on the sprite's own slot, so two emitters drawing with one texture share one
        // bake, and it is made when the texture is opened for upload — `Residency`. Only
        // where the sprite stands, because the bake is of its alpha.
        const TextureIndex bake = mScene.textures().addSpriteLight(held.mSlot.get());
        if (bake == sNoRow)
        {
            held.mRefused.refuse(sLightingTake, room);
            return;
        }

        held.mLighting = mScene.holdReading(bake);
    }

    void EmitterResolver::releaseSprite(HeldSprite& held)
    {
        mScene.drop(std::move(held.mSlot));
        mScene.drop(std::move(held.mLighting));
    }

    void EmitterResolver::add(const osgParticle::ParticleSystem& particles, std::span<const Shading> shading,
        const osg::Matrixf& place, const std::optional<std::size_t> glow, const bool firstPerson)
    {
        // Registered the first time the emitter is seen and not the first time it has a particle
        // alive, or a flame that lights up two hundred frames later would add a texture on a frame
        // that only re-places. In a map of its own, because a sprite's texture is on no material.
        const auto [known, arrived] = mHeld.reach(&particles);
        HeldSprite& held = known->second;

        // Read where the entry arrives, and again where a link of the chain animates; every other
        // frame the reading is the one held. `Shading::mAnimatedThrough` is that scan resolved as
        // the chain is built, so no reader walks the links for it.
        const osg::StateSet* const key = shading.empty() ? nullptr : shading.back().mMaterialKey;
        if (arrived || animatedThrough(shading) || key != held.mKey.get())
        {
            describeSprite(particles, held, shading);
            if (held.mKey != nullptr && held.mKey.get() != key)
            {
                mLetGo.keep(held.mKey);
                ++mKeysLetGo;
            }
            held.mKey = key;
        }
        else if (held.mSprite.get() != nullptr && held.mSlot.empty())
            takeSprite(particles, held);
        else if (held.mSprite.get() != nullptr && held.mLighting.empty())
            takeLighting(held);

        // No image it can draw, or an image the texture table had no room for: a slot the shader
        // reads the sprite out of is what an emitter is drawn with, and it has none.
        // `describeSprite` said which. A surface that names no image draws with the white texel.
        if (!held.mUntextured && (held.mSprite.get() == nullptr || held.mSlot.empty()))
            return;

        // Noted now and read when the walk is over. Whether this system has been integrated
        // this frame depends on where its `ParticleSystemUpdater` sits among its siblings — above
        // it in everything `NifOsg` builds, but that is the content's promise and not this walk's.
        // Reading after the walk has settled is what makes the question stop existing.
        mPending.push_back(Pending{
            .mParticles = &particles,
            .mPlace = place,
            .mFalls = mPass.mFalls,
            .mGlow = glow,
            .mFade = shading.empty() ? 1.0f : shading.back().mFade.mPlacement,
            .mFirstPerson = firstPerson,
        });
    }

    void EmitterResolver::flush(const std::span<Glow> glows)
    {
        for (const Pending& pending : mPending)
            placeSprites(pending, glows);

        mPending.clear();
    }

    void EmitterResolver::placeSprites(const Pending& pending, const std::span<Glow> glows)
    {
        ExtractionStats& stats = mPass.getStats();

        const osgParticle::ParticleSystem& particles = *pending.mParticles;
        const osg::Matrixf& place = pending.mPlace;
        // Found again rather than remembered from `add`: the other emitters met after it may have
        // grown the map, and a grown map moves every entry. The walk abandons none of them.
        const auto known = mHeld.find(pending.mParticles);
        Crash::contract(known != mHeld.end(), "an emitter pending that the mirror does not hold");
        HeldSprite& held = known->second;

        const float scale = placedScale(place);

        // Which way the quad faces: a `BILLBOARD` system's is a disc facing the eye, and a `FIXED`
        // one's hangs in the world as authored, which is how Morrowind's rain is a falling streak.
        // Both axes or neither, because one alone describes no plane.
        const bool oriented = particles.getParticleAlignment() == osgParticle::ParticleSystem::FIXED
            && particles.getAlignVectorX().length2() > 0.0f && particles.getAlignVectorY().length2() > 0.0f;

        // How wide the streak is against its own length, which is all the across axis says here: the
        // march swings the width about the axis to meet the ray rather than committing the quad to
        // the plane the content picked. Neither the particle's rotation nor the placement can change
        // that length, so it is the emitter's and is taken once.
        const float width = oriented ? particles.getAlignVectorX().length() : 0.0f;
        const osg::Vec3f authored = oriented ? particles.getAlignVectorY() : osg::Vec3f();

        // Turned by the placement and not scaled by it, because a sprite's radius already
        // carries the scale: the quad reaches `mAxis * mRadius`, so scaling both would square it.
        // A placement that collapses to nothing gives a zero axis, and its sprites have no radius
        // to draw with either.
        const float inverseScale = scale > 0.0f ? 1.0f / scale : 0.0f;
        const auto orient
            = [&](const osg::Vec3f& axis) { return osg::Matrixf::transform3x3(axis, place) * inverseScale; };

        // The angle one run of particles shares, and the axis it gave. A shooter fires every
        // particle it makes with the same angle, so a frame of rain is one or two runs — and this is
        // what keeps it from building a rotation matrix per drop.
        osg::Vec3f angle;
        osg::Vec3f axis = orient(authored);

        // What the content's controllers simulated, so a number that is not finite is data: the
        // particle is refused and the emitter's bound measured over the rest. One that is finite
        // and draws nothing — no size, no alpha, an axis folded flat — draws nothing in the game
        // either.
        const auto readParticle
            = [&](const osgParticle::Particle& particle) -> Result<std::optional<Sprite>, std::string_view> {
            const float radius = particle.getCurrentSize() * scale;
            if (!std::isfinite(radius))
                return Err{ "a particle's size is not a finite number" };
            if (!(radius > 0.0f))
                return std::nullopt;

            // `getCurrentColor`'s alpha and `getCurrentAlpha` are two separate ramps and the rasterizer multiplies
            // them; `ParticleColorAffector` forces the first to one, and multiplying both keeps that a fact about the
            // data. Both are the vertex's, and the material's mode says whether the vertex is read at all
            // (`HeldSprite::mVertexColour`). A blend that adds whole reads no alpha at all, so its sprite is all there
            // whatever its ramps say, and what it adds is its texture's colour (`EMITTER_ADD_WHOLE`).
            const bool tinted = held.mVertexColour == VertexColour::Tint || held.mVertexColour == VertexColour::Diffuse;
            const osg::Vec4f vertex = particle.getCurrentColor();
            const osg::Vec3f colour = tinted ? decodeColour(vertex) : held.mDiffuseColour;
            // The material's own opacity under a tint as well: the vertex replaces its diffuse,
            // and the `alpha` uniform it carried stands. And the fade, as every fragment the
            // rasterizer draws is multiplied by `alpha * actorFade`.
            const float opacity = tinted ? vertex.a() * particle.getCurrentAlpha() * held.mOpacity : held.mOpacity;
            const float alpha = held.mBlend == BlendKind::AddWhole ? 1.0f : opacity * pending.mFade;
            if (!std::isfinite(alpha) || !isFinite(colour))
                return Err{ "a particle's colour is not a finite number" };
            if (!(alpha > 0.0f))
                return std::nullopt;

            const osg::Vec3f stood = particle.getPosition() * place;
            if (!isFinite(stood))
                return Err{ "a particle's place is not a finite number" };

            if (particle.getAngle() != angle)
            {
                angle = particle.getAngle();
                axis = orient(leant(authored, angle));
            }

            const float along = axis.length2();
            if (!std::isfinite(along))
                return Err{ "a particle's axis is not a finite number" };
            if (oriented && !(along > 0.0f))
                return std::nullopt;

            return Sprite{
                .mPosition = stood,
                .mRadius = radius,
                .mAxis = axis,
                .mColour = colour,
                .mAlpha = alpha,
            };
        };

        // The first reason a pass meets, reported once for the emitter: a refusal is named once
        // however many particles share it.
        std::string_view refused;

        mSpriteScratch.clear();
        const std::int32_t alive = particles.numParticles();
        for (std::int32_t at = 0; at < alive; ++at)
        {
            const osgParticle::Particle* particle = particles.getParticle(at);

            // A dead slot keeps its last position and is waiting to be born again. Drawing one is a
            // spark frozen where the previous one expired.
            if (!particle->isAlive())
                continue;

            const Result<std::optional<Sprite>, std::string_view> sprite = readParticle(*particle);
            if (!sprite.isOk())
            {
                if (refused.empty())
                    refused = sprite.error();
            }
            else if (sprite.value().has_value())
                mSpriteScratch.push_back(*sprite.value());
        }

        if (!refused.empty())
            mScene.refusals().refuse(Refused::Sprites, particles.getName(), refused);

        if (mSpriteScratch.empty())
            return;

        // An untextured system is the white texel coloured by its particles, as the rasterizer
        // draws one, and lit as a flat card, having no alpha to bake.
        const TextureIndex texture = held.mUntextured ? TextureIndex(Shaders::TEXTURE_NEUTRAL) : held.mSlot.get();
        mScene.addEmitter(mSpriteScratch,
            EmitterSpec{ .mTexture = texture,
                .mBlend = held.mBlend,
                .mWidth = width,
                .mLighting = held.mLighting.get(),
                .mFalls = pending.mFalls,
                .mFirstPerson = pending.mFirstPerson });

        ++stats.mEmitters;
        stats.mSprites += static_cast<std::uint32_t>(mSpriteScratch.size());

        // What a flame under an effect adds to the effect's lamp. The mean is read at the first
        // flame that asks and never for smoke, whose glow reads nothing of it.
        const SpriteEmitter& emitter = mScene.emitters().back();
        if (pending.mGlow.has_value() && emitter.isAdditive())
        {
            if (held.mUntextured)
                glows[*pending.mGlow].addSprites(emitter, mSpriteScratch, Shaders::UNTEXTURED_ALBEDO);
            else
            {
                if (held.mFacts == nullptr)
                    held.mFacts = &mThread.factsOf(*held.mSprite.get());

                glows[*pending.mGlow].addSprites(emitter, mSpriteScratch, meanUnder(held.mFacts->mMean, held.mBlend));
            }
        }
    }

    std::uint32_t EmitterResolver::retire(Released& released)
    {
        // After the flush, because a pending emitter points into the map this erases from.
        assert(mPending.empty() && "a sweep with emitters noted and not yet placed");

        // The sprite's own references go back with the emitter that took them, which is what makes
        // an emitter leaving enough to free its textures — a frame where no mesh and no material
        // died is exactly the frame the mirror's sweep returns from without looking.
        released.keepAll(mLetGo);
        const std::uint32_t systemsGone = mHeld.retire(released, [&](HeldSprite& gone) {
            releaseSprite(gone);
            released.keep(gone.mSprite.mImage);
            released.keep(gone.mKey);
        });
        return std::exchange(mKeysLetGo, 0u) + systemsGone;
    }

    EmitterResolver::~EmitterResolver()
    {
        mHeld.clear([this](HeldSprite& held) { releaseSprite(held); });
    }
}
