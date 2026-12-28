#include <initializer_list>
#include <span>
#include <vector>

#include <gtest/gtest.h>

#include <osg/PolygonMode>
#include <osg/StateSet>
#include <osg/Uniform>
#include <osg/ref_ptr>

#include <components/rtx/containers/runs.hpp>
#include <components/rtx/mirror/reading/chainkeys.hpp>
#include <components/rtx/mirror/reading/released.hpp>
#include <components/rtx/mirror/reading/shading.hpp>

namespace Rtx
{
    namespace
    {
        /// A state set carrying no uniform at all inherits what the chain already had.
        ///
        /// **Nearly every state set in the world is this one**, which is why the empty answer is
        /// asked for before the two names are. `fadeThrough` runs at every node and every drawable a
        /// walk enters, and `osg::StateSet::getUniform` searches a map keyed on `std::string`.
        TEST(RtxShadingTest, aStateSetWithNoUniformInheritsWhatTheChainHad)
        {
            const osg::ref_ptr<osg::StateSet> bare = new osg::StateSet;

            EXPECT_EQ(fadeThrough(*bare, Fade{}).mPlacement, 1.0f);
            const Fade faded = fadeThrough(*bare, Fade{ .mPlacement = 0.25f, .mActor = 0.5f });
            EXPECT_EQ(faded.mPlacement, 0.25f) << "the chain's own fade was not carried through";
            EXPECT_EQ(faded.mActor, 0.5f);

            // **And a link built under a chain carries it**, as both walks build theirs: the first
            // link from the defaults, a controller's link animated through everything under it,
            // and the fade of the link above carried down.
            MirrorPass pass;
            ChainKeys keys(pass);
            const Shading first = Shading::under({}, *bare, {}, &keys);
            EXPECT_EQ(first.mStateSet, bare.get());
            EXPECT_EQ(first.mFade.mPlacement, 1.0f);
            EXPECT_FALSE(first.mAnimated);
            EXPECT_FALSE(first.mAnimatedThrough);
            EXPECT_TRUE(first.mFlipbooks.empty());

            // A controller's copy is animated whether or not a flipbook turns it, and carries the run of those
            // that do.
            const Rtx::Run flipbooks{ .mOffset = 3, .mCount = 2 };
            const Shading turned
                = Shading::under({}, *bare, Shading::Controlled{ .mRewritten = true, .mFlipbooks = flipbooks }, &keys);
            EXPECT_TRUE(turned.mAnimated);
            EXPECT_TRUE(turned.mAnimatedThrough);
            EXPECT_EQ(turned.mFlipbooks, flipbooks);
            const Shading written = Shading::under({}, *bare, Shading::Controlled{ .mRewritten = true }, &keys);
            EXPECT_TRUE(written.mAnimated);
            EXPECT_TRUE(written.mFlipbooks.empty());

            // A template's link carries its flipbooks and is nobody's to rewrite.
            const Shading rested = Shading::under({}, *bare, Shading::Controlled{ .mFlipbooks = flipbooks }, &keys);
            EXPECT_FALSE(rested.mAnimated);
            EXPECT_FALSE(rested.mAnimatedThrough);
            EXPECT_EQ(rested.mFlipbooks, flipbooks);

            const Shading controller{ .mStateSet = bare.get(),
                .mFade = Fade{ .mPlacement = 0.25f, .mActor = 0.5f },
                .mAnimated = true,
                .mAnimatedThrough = true };
            const Shading below = Shading::under(std::span(&controller, 1), *bare, {}, &keys);
            EXPECT_FALSE(below.mAnimated) << "a link was animated for its controller above";
            EXPECT_TRUE(below.mAnimatedThrough) << "what stands under a controller is not animated by it";
            EXPECT_EQ(below.mFade.mPlacement, 0.25f) << "the fade above was not carried down";
        }

        /// **A wireframe's faces are lines all the way down the chain**, as OpenGL resolves the nearest
        /// `osg::PolygonMode` (`linesThrough`): a parent's lines reach a child that states nothing, a child that
        /// fills again is faces, a parent's `OVERRIDE` holds against that child, and a `PROTECTED` child fills
        /// through it. Points are no faces either; a back drawn as lines leaves the front a face.
        TEST(RtxShadingTest, aWireframeIsLinesDownTheChainAsOpenGLResolvesIt)
        {
            const auto stating = [](osg::PolygonMode::Mode front, osg::StateAttribute::OverrideValue flags) {
                osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
                osg::ref_ptr<osg::PolygonMode> mode = new osg::PolygonMode;
                mode->setMode(osg::PolygonMode::FRONT, front);
                state->setAttribute(mode, flags);
                return state;
            };
            const auto through = [](std::initializer_list<const osg::StateSet*> chain) {
                std::vector<Shading> links;
                for (const osg::StateSet* state : chain)
                    links.push_back(Shading::under(links, *state, {}, nullptr));
                return linesThrough(links);
            };
            const osg::ref_ptr<osg::StateSet> bare = new osg::StateSet;
            const osg::ref_ptr<osg::StateSet> lines = stating(osg::PolygonMode::LINE, osg::StateAttribute::ON);
            const osg::ref_ptr<osg::StateSet> points = stating(osg::PolygonMode::POINT, osg::StateAttribute::ON);
            const osg::ref_ptr<osg::StateSet> fill = stating(osg::PolygonMode::FILL, osg::StateAttribute::ON);
            const osg::ref_ptr<osg::StateSet> forced = stating(osg::PolygonMode::LINE, osg::StateAttribute::OVERRIDE);
            const osg::ref_ptr<osg::StateSet> kept = stating(osg::PolygonMode::FILL, osg::StateAttribute::PROTECTED);

            EXPECT_FALSE(through({ bare.get() }));
            EXPECT_FALSE(linesThrough({}));
            EXPECT_TRUE(through({ lines.get() }));
            EXPECT_TRUE(through({ points.get() }));
            EXPECT_TRUE(through({ lines.get(), bare.get() })) << "a child stating nothing";
            EXPECT_FALSE(through({ lines.get(), fill.get() })) << "a child that fills again";
            EXPECT_TRUE(through({ forced.get(), fill.get() })) << "an override above";
            EXPECT_FALSE(through({ forced.get(), kept.get() })) << "a protected child under an override";

            osg::ref_ptr<osg::StateSet> backLines = new osg::StateSet;
            backLines->setAttribute(new osg::PolygonMode(osg::PolygonMode::BACK, osg::PolygonMode::LINE));
            EXPECT_FALSE(through({ backLines.get() })) << "the back drawn as lines";
        }

        /// **A chain is keyed by every link that states anything** (`ChainKeys`). Two parents that
        /// name two textures over one shared state set make two keys, and the same chain met again
        /// makes the same one. The first stating link is its own key, a link that states nothing
        /// keeps the key above it, and a chain where nothing states anything keys on its nearest
        /// link. A pair goes once nothing but the table holds its key, and the pair above it with it.
        TEST(RtxShadingTest, aChainIsKeyedByEveryLinkThatStatesAnything)
        {
            const auto stating = [] {
                osg::ref_ptr<osg::StateSet> stateSet = new osg::StateSet;
                stateSet->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
                return stateSet;
            };
            const osg::ref_ptr<osg::StateSet> first = stating();
            const osg::ref_ptr<osg::StateSet> second = stating();
            const osg::ref_ptr<osg::StateSet> shared = stating();
            const osg::ref_ptr<osg::StateSet> bare = new osg::StateSet;

            MirrorPass pass;
            ChainKeys keys(pass);
            const auto keyOf = [&](std::initializer_list<const osg::StateSet*> links) {
                std::vector<Shading> chain;
                const osg::StateSet* key = nullptr;
                for (const osg::StateSet* link : links)
                    key = chain.emplace_back(Shading::under(chain, *link, {}, &keys)).materialKey();
                return key;
            };

            EXPECT_EQ(keyOf({ bare.get() }), bare.get()) << "nothing states anything";
            EXPECT_EQ(keyOf({ bare.get(), first.get(), bare.get() }), first.get()) << "the one stating link";

            const osg::StateSet* const underFirst = keyOf({ first.get(), shared.get() });
            const osg::StateSet* const underSecond = keyOf({ second.get(), shared.get() });
            EXPECT_NE(underFirst, shared.get());
            EXPECT_NE(underFirst, underSecond) << "one shared state set under two parents is one material";
            EXPECT_EQ(keyOf({ first.get(), bare.get(), shared.get(), bare.get() }), underFirst)
                << "the same chain of stating links met again";
            EXPECT_EQ(keys.size(), 2u);

            const osg::StateSet* const deeper = keyOf({ first.get(), shared.get(), second.get() });
            EXPECT_EQ(keys.size(), 3u);

            // Held as a material entry holds its key: the deeper pair holds the pair above it. Swept
            // at an epoch no walk met any pair in.
            Released released;
            osg::ref_ptr<const osg::StateSet> held = deeper;
            ++pass.mEpoch;
            keys.retire(released);
            EXPECT_EQ(keys.size(), 2u) << "the pair under the second parent is held by nothing";
            EXPECT_EQ(keyOf({ first.get(), shared.get(), second.get() }), deeper) << "a held key is found again";

            // **Let go of into the sink, as a material's sweep lets go of its key**: what the sink holds is no hold on
            // a key. Each pair that goes puts its key, the key above it and its own link in the sink, three references;
            // one pair went at the first sweep and two go at this one, beside the key the sink was handed:
            // 3 + 1 + 2 · 3 = 10.
            released.keep(held);
            held = nullptr;

            // **A pair the epoch's walk met is kept, held or not**: the deeper chain was met again
            // above, at this epoch, and a chain whose key nothing holds — an emitter's, the
            // water's, a refused mesh's — would otherwise be erased under a node that still stands.
            keys.retire(released);
            EXPECT_EQ(keys.size(), 2u) << "a pair this epoch met was erased";

            ++pass.mEpoch;
            keys.retire(released);
            EXPECT_EQ(keys.size(), 0u) << "the deeper pair, and then the pair above it";
            EXPECT_EQ(released.get().size(), 10u) << "what the pairs held went elsewhere than the sink";
        }

        /// A state set carrying a uniform that is not the fade inherits too.
        ///
        /// **The guard is on the list and not on the answer**, so a state set with something else on
        /// it still has to reach the two lookups and come back with what it was given.
        TEST(RtxShadingTest, aStateSetWithAnotherUniformInheritsAsWell)
        {
            const osg::ref_ptr<osg::StateSet> other = new osg::StateSet;
            other->addUniform(new osg::Uniform("useNormalAsColor", 1));

            EXPECT_EQ(fadeThrough(*other, Fade{ .mPlacement = 0.5f, .mActor = 0.5f }).mPlacement, 0.5f);
        }

        /// The fade the game writes is read, and the alpha beside it is multiplied into it.
        ///
        /// `MWRender::TransparencyUpdater` writes `actorFade`, and Invisibility and Chameleon ride `alpha` on the same
        /// state set. Three quarters of a half is three eighths, and the inherited fade is replaced rather than
        /// multiplied: the nearest state set carrying the pair is the whole answer.
        ///
        /// **And a nearer `alpha` replaces the actor's and keeps its fade**, as the rasterizer's state stack resolves
        /// the two uniforms apart: a cast effect's root on an invisible caster states an `alpha` of one, so the
        /// placement under it is faded by the actor's three quarters alone, and the material reads its own `alpha`.
        TEST(RtxShadingTest, theFadeAndTheAlphaAreMultipliedAndANearerAlphaReplacesTheActors)
        {
            const osg::ref_ptr<osg::StateSet> fading = new osg::StateSet;
            fading->addUniform(new osg::Uniform("actorFade", 0.75f));

            EXPECT_FLOAT_EQ(fadeThrough(*fading, Fade{}).mPlacement, 0.75f);
            EXPECT_FLOAT_EQ(fadeThrough(*fading, Fade{ .mPlacement = 0.1f, .mActor = 0.1f }).mPlacement, 0.75f)
                << "an inherited fade was multiplied rather than replaced";

            fading->addUniform(new osg::Uniform("alpha", 0.5f));
            const Fade actor = fadeThrough(*fading, Fade{});
            EXPECT_FLOAT_EQ(actor.mPlacement, 0.375f);
            EXPECT_FLOAT_EQ(actor.mActor, 0.75f);

            const osg::ref_ptr<osg::StateSet> cast = new osg::StateSet;
            cast->addUniform(new osg::Uniform("alpha", 1.0f));
            const Fade under = fadeThrough(*cast, actor);
            EXPECT_FLOAT_EQ(under.mPlacement, 0.75f) << "the invisibility's alpha reached a cast effect";
            EXPECT_FLOAT_EQ(under.mActor, 0.75f);
        }
    }
}
