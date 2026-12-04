#include "materialresolver.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

#include <osg/Callback>
#include <osg/CopyOp>
#include <osg/Image>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Vec2f>
#include <osg/Vec4f>

#include <components/crashcatcher/crash.hpp>
#include <components/nifosg/controller.hpp>
#include <components/rtx/common/runs.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/materialtable.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/surface.hpp>
#include <components/sceneutil/embeddedimage.hpp>
#include <components/sceneutil/statesetupdater.hpp>
#include <components/vfs/pathutil.hpp>

#include "extractionstats.hpp"
#include "shading.hpp"
#include "surfacedescription.hpp"

namespace Rtx
{
    namespace
    {
        /// What the sea's material is keyed on: the state set it has not got (`resolveWater`).
        /// Nothing else in the world can key as null, because a shading chain's entries come from
        /// `SceneExtractor::Traversal::pushShading`, which takes a reference.
        constexpr const osg::StateSet* sSea = nullptr;

        /// Every state-set controller on `node`'s two chains, into `into`, in the order the
        /// rasterizer runs them: the update traversal's chain before the cull traversal's, so a fade
        /// applied at cull lands over a glow applied at update. `NifOsg` hangs anything marked
        /// `AnimFlag_AutoPlay` from a cull callback and everything else from an update callback.
        std::size_t findUpdaters(osg::Node& node, std::span<SceneUtil::StateSetUpdater*> into)
        {
            std::size_t count = 0;
            for (osg::Callback* chain : { node.getUpdateCallback(), node.getCullCallback() })
                for (osg::Callback* callback = chain; callback != nullptr; callback = callback->getNestedCallback())
                    if (auto* updater = dynamic_cast<SceneUtil::StateSetUpdater*>(callback);
                        updater != nullptr && count < into.size())
                        into[count++] = updater;

            return count;
        }

        /// The map of `described` a flipbook of `frames` turns: the first whose image is one of them, and nothing
        /// where it turns a unit no map is read at. A bump or a gloss map only beside an environment map, as
        /// `describe` binds them.
        std::optional<SurfaceMap> mapTurnedBy(
            const SurfaceDescription& described, const std::span<const osg::ref_ptr<osg::Texture2D>> frames)
        {
            const bool mirrors = described.getTexture(SurfaceMap::Environment) != nullptr;
            for (std::size_t at = 0; at < sSurfaceMapCount; ++at)
            {
                const auto map = static_cast<SurfaceMap>(at);
                if ((map == SurfaceMap::Bump || map == SurfaceMap::Gloss) && !mirrors)
                    continue;
                const osg::Image* const image = described.getTexture(map);
                if (image != nullptr && std::ranges::any_of(frames, [&](const osg::ref_ptr<osg::Texture2D>& frame) {
                        return frame != nullptr && frame->getImage(0) == image;
                    }))
                    return map;
            }
            return std::nullopt;
        }

        /// The unit whose transform `map` is read through, and nothing for the map read by direction: the pairing
        /// `MaterialTable` asks a material's own maps by, the diffuse's companions at its place.
        std::optional<std::uint8_t> unitReadThrough(const SurfaceDescription& described, const SurfaceMap map)
        {
            switch (map)
            {
                case SurfaceMap::Environment:
                    return std::nullopt;
                case SurfaceMap::Normal:
                case SurfaceMap::Specular:
                    return described.getUnit(SurfaceMap::Diffuse);
                default:
                    return described.getUnit(map);
            }
        }

        /// The one fact of its diffuse texels a blended material keeps: the mean an additive sheet glows by, or what a
        /// blend over what is behind's alpha is.
        void takeBlendFact(const ImageFacts& facts, Material& into)
        {
            if (into.isAdditive())
                into.mDiffuseMean = meanUnder(facts.mMean, into.mBlend);
            else if (!facts.mReachesSolid)
                into.mDiffuseAlpha = DiffuseAlpha::NeverSolid;
            else
                into.mDiffuseAlpha
                    = facts.mCutMisstates >= sPaneCutMisstates ? DiffuseAlpha::Translucent : DiffuseAlpha::Mask;
        }
    }

    MaterialResolver::ChainShape MaterialResolver::ChainShape::of(const osg::Node& node)
    {
        // Pointers down chains of one or two, against the casts `findUpdaters` takes; the update
        // chain first, as `findUpdaters` reads them.
        ChainShape shape;
        const std::array<const osg::Callback*, 2> chains{ node.getUpdateCallback(), node.getCullCallback() };
        for (std::size_t at = 0; at < chains.size(); ++at)
        {
            for (const osg::Callback* callback = chains[at]; callback != nullptr;
                callback = callback->getNestedCallback())
            {
                if (shape.mCount == sMostCallbacks)
                {
                    shape.mWhole = false;
                    return shape;
                }
                shape.mCallbacks[shape.mCount++] = callback;
            }
            if (at == 0)
                shape.mUpdates = shape.mCount;
        }
        return shape;
    }

    bool MaterialResolver::carriesUpdater(const osg::Node& node)
    {
        for (const osg::Callback* chain : { node.getUpdateCallback(), node.getCullCallback() })
            for (const osg::Callback* callback = chain; callback != nullptr; callback = callback->getNestedCallback())
            {
                if (mUpdaterClasses.of(typeid(*callback),
                        [&] { return dynamic_cast<const SceneUtil::StateSetUpdater*>(callback) != nullptr; }))
                    return true;
            }
        return false;
    }

    MaterialResolver::Animation MaterialResolver::animate(
        osg::Node& node, const std::size_t placement, osg::NodeVisitor* visitor)
    {
        // Asked of every node in the graph every frame. **An entry only where a chain holds a controller of state
        // sets**: upstream hangs a light list callback on every object root (`Animation`), so a test for any callback
        // at all made an entry for every reference. A chain is read by the classes of its callbacks, each class asked
        // once.
        if (!carriesUpdater(node))
            return Animation{};

        // The casts are taken when the chains change, not per frame. The entry remembers what it
        // found and what the chains looked like when it found it; a controller swapped, appended or
        // removed under the walk changes the signature, and a node whose chains carry no updater
        // keeps a null one.
        const auto [entry, arrived] = mAnimated.reach(Placement{ .mNode = &node, .mPath = placement });
        Animated& held = entry->second;
        const ChainShape chains = ChainShape::of(node);
        if (arrived || !held.mChains.matches(chains))
        {
            held.mChains.hold(chains);

            std::array<SceneUtil::StateSetUpdater*, sMostUpdaters> found{};
            const std::size_t count = findUpdaters(node, found);

            if (count != held.mUpdaterCount
                || !std::equal(found.data(), found.data() + count, held.mUpdaters.begin(),
                    [](const SceneUtil::StateSetUpdater* probed, const osg::ref_ptr<SceneUtil::StateSetUpdater>& kept) {
                        return probed == kept.get();
                    }))
            {
                for (std::size_t at = 0; at < held.mUpdaters.size(); ++at)
                    held.mUpdaters[at] = at < count ? found[at] : nullptr;
                held.mUpdaterCount = count;
                held.mSetUp = false;

                // The flipbooks among them, each the controller's own list, which the entry's hold on the controller
                // keeps standing: read here, where the casts are, and never per frame.
                if (!held.mFlipbooks.empty())
                    mFlipbooks.release(std::exchange(held.mFlipbooks, Run{}));
                std::array<Flipbook, sMostUpdaters> flipbooks;
                std::size_t flipbookCount = 0;
                for (std::size_t at = 0; at < count; ++at)
                    if (auto* const flip = dynamic_cast<NifOsg::FlipController*>(found[at]);
                        flip != nullptr && !flip->getTextures().empty())
                        flipbooks[flipbookCount++] = Flipbook(flip->getTextures());
                if (flipbookCount != 0)
                    held.mFlipbooks = mFlipbooks.allocate(std::span<const Flipbook>(flipbooks.data(), flipbookCount));
            }
        }

        const std::span<const osg::ref_ptr<SceneUtil::StateSetUpdater>> updaters(
            held.mUpdaters.data(), held.mUpdaterCount);
        if (updaters.empty())
            return Animation{};

        for (std::size_t at = 0; at < updaters.size(); ++at)
            held.mSetUp = held.mSetUp && updaters[at]->getGeneration() == held.mGenerations[at];

        // **Set up again whenever the controllers that apply to it change, or one asks to be**, so none applies to a
        // state set it did not set up: a fade after a glow would read the uniforms the glow's defaults never made, a
        // fade that went would leave its blend and alpha behind, and a glow that ended its last sheet. Reset in place
        // rather than made anew, because the address is what the material table keys the surface by.
        if (!held.mSetUp)
        {
            held.mSetUp = true;

            if (held.mStateSet == nullptr)
                held.mStateSet = new osg::StateSet;
            held.mStateSet->clear();

            // A shallow copy of what the node already wears: `applyCull` starts from an empty state set and lets the
            // rasterizer's state stack supply the rest, so a fire would lose its material along with its animation.
            // Read rather than created, because `getOrCreateStateSet` would leave an empty one on a node that had none,
            // pushed over the material a parent was contributing.
            if (const osg::StateSet* base = node.getStateSet(); base != nullptr)
            {
                held.mStateSet->merge(*base);

                // `merge` leaves the bin to the set merged into.
                held.mStateSet->setRenderingHint(base->getRenderingHint());
                held.mStateSet->setRenderBinDetails(base->getBinNumber(), base->getBinName(), base->getRenderBinMode());
                held.mStateSet->setNestRenderBins(base->getNestRenderBins());
            }
            for (const osg::ref_ptr<SceneUtil::StateSetUpdater>& updater : updaters)
                updater->setDefaults(held.mStateSet);
        }

        for (std::size_t at = 0; at < updaters.size(); ++at)
        {
            updaters[at]->apply(held.mStateSet, visitor);
            held.mGenerations[at] = updaters[at]->getGeneration();
        }
        return Animation{ .mStateSet = held.mStateSet, .mFlipbooks = held.mFlipbooks };
    }

    MaterialResolver::Entry MaterialResolver::reuse(const osg::StateSet* const key)
    {
        const Entry known = mMaterials.find(key);
        if (known == mMaterials.end())
            return known;

        ++mPass.getStats().mMaterialsReused;
        mMaterials.stamp(known);

        return known;
    }

    MaterialResolver::Entry MaterialResolver::adopt(const osg::StateSet* const key, const Material& material)
    {
        MaterialHold row = mScene.holdMaterial(mScene.addMaterial(material), HoldTier::Kept);
        ++mPass.getStats().mMaterialsAdded;

        return mMaterials.add(key, HeldMaterial{ .mRow = std::move(row) });
    }

    void MaterialResolver::releaseWorn(const Worn& worn)
    {
        for (std::size_t at = 0; at < worn.mCount; ++at)
        {
            const auto held = mTextureOf.find(worn.mImages[at]);
            Crash::contract(held != mTextureOf.end(), "a worn image the mirror does not hold");
            mTextureOf.drop(held);
        }
        releaseAhead(worn.mAheadImages);
    }

    void MaterialResolver::releaseAhead(const Run images)
    {
        for (const osg::Image* const image : images.in(mAheadImages.getAll()))
        {
            const auto held = mTextureOf.find(image);
            Crash::contract(held != mTextureOf.end(), "a frame held ahead that the mirror does not hold");
            mTextureOf.drop(held);
        }
        if (!images.empty())
            mAheadImages.release(images);
    }

    void MaterialResolver::takeAhead(const SurfaceDescription& described, const SpecularLayout layout,
        const std::span<const Flipbook> flipbooks, Worn& worn)
    {
        assert(flipbooks.size() <= Worn::sFlipbooksMost && "more flipbooks than a material holds the frames of");
        assert(!worn.mAheadMoved && "frames taken ahead that the scene's material was never handed");

        std::array<Worn::Ahead, Worn::sFlipbooksMost> wanted{};
        std::uint8_t count = 0;
        for (const Flipbook& flipbook : flipbooks)
            if (const std::optional<SurfaceMap> map = mapTurnedBy(described, flipbook); map.has_value())
                wanted[count++] = Worn::Ahead{ .mFrames = flipbook.data(),
                    .mFrameCount = flipbook.size(),
                    .mMap = *map,
                    .mEncoding = described.encodingOf(*map, layout),
                    .mPartner = described.partnerOf(*map, layout),
                    .mUnit = unitReadThrough(described, *map) };

        // Every frame but a flipbook's first: the list is the controller's for its life, and a map is bound one way.
        if (count == worn.mAheadCount && std::equal(wanted.begin(), wanted.begin() + count, worn.mAhead.begin()))
            return;

        mAheadTaken.clear();
        mAheadFrames.clear();
        for (const Worn::Ahead& ahead : std::span<const Worn::Ahead>(wanted.data(), count))
        {
            for (const osg::ref_ptr<osg::Texture2D>& frame : Flipbook(ahead.mFrames, ahead.mFrameCount))
            {
                if (frame == nullptr)
                    continue;
                const TextureUse use = textureUseOf(*frame);
                if (mAheadFrames.size() == MaterialTable::sFramesMost)
                {
                    mScene.refusals().refuse(Refused::Texture,
                        use.get() != nullptr ? SceneUtil::EmbeddedImage::nameOf(*use.get()) : std::string_view(),
                        "it and the frames after it stand past what a material holds of its flipbooks ahead "
                        "(`MaterialTable::sFramesMost`), and each arrives as its flipbook turns to it");
                    break;
                }

                // Not worn: the hold below is the frame's, for as long as the material holds its flipbook.
                const TextureIndex slot = takeTexture(use, nullptr, ahead.mEncoding, ahead.mPartner);
                if (slot == sNoRow)
                    continue;
                mTextureOf.hold(mTextureOf.find(use.get()));
                mAheadTaken.push_back(use.get());
                mAheadFrames.push_back(MaterialFrame{ .mTexture = slot, .mUnit = ahead.mUnit });
            }
        }

        // The new frames held before the old are given back, so a frame of both keeps its entry and its slot.
        releaseAhead(worn.mAheadImages);
        worn.mAheadImages
            = mAheadTaken.empty() ? Run{} : mAheadImages.allocate(std::span<const osg::Image* const>(mAheadTaken));
        worn.mAhead = wanted;
        worn.mAheadCount = count;
        worn.mAheadMoved = true;
    }

    void MaterialResolver::handAhead(const MaterialIndex material, Worn& worn)
    {
        if (!worn.mAheadMoved)
            return;

        // What the `takeAhead` of this material's read left, which nothing has read since.
        mScene.setFrames(material, mAheadFrames);
        worn.mAheadMoved = false;
    }

    MaterialResolver::Resolved MaterialResolver::resolveWater()
    {
        // One material for the sea, identified by the state set it has not got: water has no
        // albedo, `MWRender::Water` swaps its node's state set between two copies every frame, and
        // with `water shader = true` there is no state set on the node at all. In the map under
        // `sSea` rather than beside it, so that one sweep and one count answer for every material.
        if (const Entry held = reuse(sSea); held != mMaterials.end())
            return Resolved{ .mIndex = held->second.mRow.get(), .mKey = sSea };

        // **Drawn from both faces**, which is what `SceneUtil::createSimpleWaterStateSet` says by
        // turning `GL_CULL_FACE` off: a swimmer looks up at the surface from under it.
        return Resolved{ .mIndex
            = adopt(sSea, Material{ .mKind = MaterialKind::Water, .mTwoSided = true })->second.mRow.get(),
            .mKey = sSea };
    }

    MaterialReading MaterialResolver::read(std::span<const Shading> shading, ThreadContent& thread)
    {
        if (shading.empty())
            return MaterialReading{};

        MaterialReading reading;
        if (!describeSurface(shading, reading.mDescribed.emplace()))
        {
            reading.mDescribed.reset();
            return reading;
        }

        // Off the description the material is copied from, so the reader walks the texels of
        // exactly the images `describe` would.
        const SurfaceDescription& described = *reading.mDescribed;
        const osg::Image* const diffuse = described.getTexture(SurfaceMap::Diffuse);

        if (described.mAlphaMode == AlphaMode::Blend && diffuse != nullptr
            && !SceneUtil::EmbeddedImage::nameOf(*diffuse).empty())
            reading.mDiffuseFacts = thread.factsOf(*diffuse);

        // And the heights a normal map's relief spans, for every surface whose normal map carries one:
        // a cutout's as well, which `describe` then leaves unread, since the file's facts are kept for
        // every material that names it.
        if (const osg::Image* const normal = described.getTexture(SurfaceMap::Normal);
            described.mNormalHeight && normal != nullptr && !SceneUtil::EmbeddedImage::nameOf(*normal).empty())
            reading.mNormalFacts = thread.factsOf(*normal);

        // And what the `_spec` map's channels mean, which every surface wearing one binds its maps by.
        if (const osg::Image* const specular = described.getTexture(SurfaceMap::Specular);
            specular != nullptr && !SceneUtil::EmbeddedImage::nameOf(*specular).empty())
            reading.mSpecularFacts = thread.factsOf(*specular);

        return reading;
    }

    void MaterialResolver::chainOf(const std::span<const Shading> shading, std::vector<const osg::StateSet*>& into)
    {
        assert(!animatedThrough(shading) && "a reading of a chain a controller stands on");

        const std::size_t first = into.size();
        for (const Shading& link : shading)
            if (link.mStates)
                into.push_back(link.mStateSet);

        if (into.size() == first && !shading.empty())
            into.push_back(shading.back().mStateSet);
    }

    MaterialIndex MaterialResolver::adopt(const osg::StateSet* const key, const MaterialReading& reading)
    {
        if (key == nullptr)
            return sNoRow;

        Entry known = reuse(key);
        if (known == mMaterials.end())
            known = adopt(key, describe(reading, nullptr, {}));

        mMaterials.hold(known);
        return known->second.mRow.get();
    }

    void MaterialResolver::release(const osg::StateSet* const key)
    {
        if (key == nullptr)
            return;

        const auto known = mMaterials.find(key);
        Crash::contract(known != mMaterials.end(), "a material released that the mirror does not hold");
        mMaterials.drop(known);
    }

    void MaterialResolver::hold(const osg::StateSet* const key)
    {
        if (key == nullptr)
            return;

        const auto known = mMaterials.find(key);
        Crash::contract(known != mMaterials.end(), "a material held that the walk did not resolve");
        mMaterials.hold(known);
    }

    MaterialResolver::Resolved MaterialResolver::resolve(std::span<const Shading> shading)
    {
        if (shading.empty())
            return Resolved{};

        // The material's identity is the chain's key: two drawables under one chain of stating
        // state sets share their shading, and `ChainKeys` says why the nearest state set alone
        // does not.
        const Shading& own = shading.back();
        const osg::StateSet* const key = own.materialKey();

        // Read each frame where a controller rewrote the state set or one above it, whose sheet
        // the near state set's material shows.
        const bool rewritten = own.mAnimatedThrough;

        if (const Entry known = reuse(key); known != mMaterials.end())
        {
            // Read again, because a controller rewrote it since the last frame. The state set
            // is the same object — that is what lets the material keep its slot and every placement
            // standing on it stay where it is — and everything inside it is this frame's. What it
            // wears is kept across the frames, for the reason `Worn` gives.
            if (rewritten)
            {
                HeldMaterial& held = known->second;
                if (held.mWorn == sNoRow)
                    held.mWorn = takeWorn();
                Worn& worn = mWorns[held.mWorn];
                mScene.setMaterial(held.mRow.get(), readMaterial(shading, &worn));
                handAhead(held.mRow.get(), worn);
            }

            return Resolved{ .mIndex = known->second.mRow.get(), .mKey = key };
        }

        // An arrival under a controller starts wearing what it wears from its first frame.
        if (!rewritten)
            return Resolved{ .mIndex = adopt(key, readMaterial(shading, nullptr))->second.mRow.get(), .mKey = key };

        const WornIndex worn = takeWorn();
        const Material material = readMaterial(shading, &mWorns[worn]);
        const Entry added = adopt(key, material);
        added->second.mWorn = worn;
        handAhead(added->second.mRow.get(), mWorns[worn]);

        return Resolved{ .mIndex = added->second.mRow.get(), .mKey = key };
    }

    TextureIndex MaterialResolver::takeTexture(
        const TextureUse& use, Worn* const worn, const TextureEncoding encoding, const osg::Image* const partner)
    {
        ExtractionStats& stats = mPass.getStats();

        const osg::Image* const image = use.get();
        if (image == nullptr)
            return sNoRow;

        // **A texture is keyed by what names it**: a file, or a model's own image stamped with the
        // model and its record. An image with neither is one no table can find again, refused once
        // under one name, and the surface traced untextured.
        if (SceneUtil::EmbeddedImage::nameOf(*image).empty())
        {
            mScene.refusals().refuse(Refused::Texture, "an image with no name",
                "it is neither a file nor a model's own stamped image (`SceneUtil::EmbeddedImage`)");
            return sNoRow;
        }

        auto known = mTextureOf.find(image);
        if (known != mTextureOf.end())
            mTextureOf.stamp(known);
        else
            known = mTextureOf.add(image, HeldTexture{});

        HeldTexture& held = known->second;
        TextureHold* taken = &held.mSlots[static_cast<std::size_t>(encoding)][static_cast<std::size_t>(use.mWrap)];

        // A converted slot is its pair's: one taken beside another partner is that pair's, and this pair
        // keeps one of its own beside it.
        if (partner != nullptr && !taken->empty() && mScene.textures().getRows()[taken->get()].mPartner != partner)
        {
            const auto other = std::ranges::find_if(held.mOtherPairs, [&](const HeldTexture::OtherPair& pair) {
                return pair.mPartner == partner && pair.mEncoding == encoding && pair.mWrap == use.mWrap;
            });
            taken = other != held.mOtherPairs.end()
                ? &other->mSlot
                : &held.mOtherPairs
                       .emplace_back(HeldTexture::OtherPair{
                           .mPartner = partner, .mEncoding = encoding, .mWrap = use.mWrap, .mSlot = {} })
                       .mSlot;
        }
        TextureHold& slot = *taken;
        const std::uint64_t room = mScene.textures().getRoomMade();
        const auto bit = static_cast<std::uint32_t>(
            1u << (static_cast<std::size_t>(encoding) * sTextureWrapCount + static_cast<std::size_t>(use.mWrap)));
        if (slot.empty() && !held.mRefused.stands(bit, room))
        {
            // Held, because this entry is the reference. `mTextureOf` says why a slot the map names
            // has to be one nothing else can hand out.
            // A converted slot is named for both its files, which make it together.
            if (partner != nullptr)
            {
                std::string both(mThread.pathOf(*image).value());
                both += '|';
                both += mThread.pathOf(*partner).value();
                slot = mScene.takeTexture(
                    HoldTier::Kept, VFS::Path::NormalizedView(both.c_str()), *image, use.mWrap, encoding, partner);
            }
            else
                slot = mScene.takeTexture(HoldTier::Kept, mThread.pathOf(*image), *image, use.mWrap, encoding);
            if (slot.empty())
                held.mRefused.refuse(bit, room);
        }

        // A frame held ahead is held already, for as long as the material holds its flipbook.
        const auto heldAhead = [&] {
            const std::span<const osg::Image* const> ahead = worn->mAheadImages.in(mAheadImages.getAll());
            return std::ranges::find(ahead, image) != ahead.end();
        };
        if (worn != nullptr && !heldAhead())
        {
            const auto first = worn->mImages.begin();
            const auto last = first + worn->mCount;
            if (std::find(first, last, image) == last)
            {
                if (worn->mCount == Worn::sMost)
                {
                    // The oldest goes, which is the one `mNext` stands on once the ring is full.
                    const auto oldest = mTextureOf.find(worn->mImages[worn->mNext]);
                    Crash::contract(oldest != mTextureOf.end(), "a worn image the mirror does not hold");
                    mTextureOf.drop(oldest);
                    ++stats.mWornBeyondKept;
                }
                else
                    ++worn->mCount;

                worn->mImages[worn->mNext] = image;
                worn->mNext = static_cast<std::uint8_t>((worn->mNext + 1) % Worn::sMost);
                mTextureOf.hold(known);
            }
        }

        return slot.get();
    }

    const ImageFacts* MaterialResolver::takenFacts(const osg::Image* const image)
    {
        if (image == nullptr)
            return nullptr;

        // Asked only of an image `takeTexture` already met, which is the only way a material can
        // come to name one. Anything else is a texture this cannot answer for, and a material
        // keeps the answers that leave it traced as an untextured one would be.
        const auto known = mTextureOf.find(image);
        if (known == mTextureOf.end())
            return nullptr;

        // Kept by the slot, so the frames after the first find it without the name.
        const ImageFacts*& facts = known->second.mFacts;
        if (facts == nullptr)
            facts = &mThread.factsOf(*image);

        return facts;
    }

    Material MaterialResolver::readMaterial(std::span<const Shading> shading, Worn* const worn)
    {
        assert(
            (worn != nullptr) == animatedThrough(shading) && "an animated material is the one that keeps what it wore");

        // Nothing read ahead: the answers about the map are asked of the images here, where the
        // walk is, and kept against the next material that names them.
        MaterialReading reading;
        if (!describeSurface(shading, reading.mDescribed.emplace()))
            reading.mDescribed.reset();

        // The flipbooks of every controller on the chain, nearest last, and none past what a material holds.
        std::array<Flipbook, Worn::sFlipbooksMost> flipbooks;
        std::size_t count = 0;
        if (worn != nullptr)
        {
            for (const Shading& link : shading)
                for (const Flipbook& flipbook : link.mFlipbooks.in(mFlipbooks.getAll()))
                    if (count < flipbooks.size())
                        flipbooks[count++] = flipbook;
        }

        return describe(reading, worn, std::span<const Flipbook>(flipbooks.data(), count));
    }

    Material MaterialResolver::describe(
        const MaterialReading& reading, Worn* const worn, const std::span<const Flipbook> flipbooks)
    {
        assert((worn != nullptr || flipbooks.empty()) && "flipbooks handed to a material that keeps nothing");

        ExtractionStats& stats = mPass.getStats();

        Material material;

        // Before the description, because a surface nothing described is still one a controller
        // rewrites: what the flag states is a fact about the state set and not about what is in it.
        material.mAnimated = worn != nullptr;

        if (!reading.mDescribed.has_value())
        {
            ++stats.mUndescribedSurfaces;
            return material;
        }

        const SurfaceDescription* const described = &*reading.mDescribed;

        // What the surface states and the trace does not read, said once for each texture: the
        // rest of the surface is drawn.
        if (described->getUnread() != 0)
        {
            const osg::Image* const named = described->getTexture(SurfaceMap::Diffuse);
            const std::string_view name
                = named != nullptr ? SceneUtil::EmbeddedImage::nameOf(*named) : std::string_view();
            for (const UnreadState state : sUnreadStates)
                if (described->isUnread(state))
                    mScene.refusals().refuse(Refused::Surface, name, whyUnread(state));
        }

        // Kept, because the medium test below asks about the same image and asking the description
        // twice for it is asking twice.
        const osg::Image* const diffuse = described->getTexture(SurfaceMap::Diffuse);

        // **What the `_spec` map means, measured on it** (`ImageFacts::mSpecularLayout`): a classic map makes, with
        // its diffuse, a base colour and a metal-roughness map, each slot keyed by both files. The reader's answer
        // where it made one, so the frame reads no texel of it.
        const osg::Image* const specular = described->getTexture(SurfaceMap::Specular);
        const SpecularLayout layout = specular != nullptr && !SceneUtil::EmbeddedImage::nameOf(*specular).empty()
            ? (reading.mSpecularFacts.has_value() ? *reading.mSpecularFacts : mThread.factsOf(*specular))
                  .mSpecularLayout
            : SpecularLayout::MetalRoughness;

        // Before the maps, so the frame a flipbook shows now is met held ahead and not as one newly worn.
        if (worn != nullptr)
            takeAhead(*described, layout, flipbooks, *worn);

        // Every map bound by the surface's one rule (`encodingOf`, `partnerOf`), which the loading
        // screen's preparation binds by too.
        const auto bound = [&](const SurfaceMap map) {
            return takeTexture(described->getTextureUse(map), worn, described->encodingOf(map, layout),
                described->partnerOf(map, layout));
        };
        material.mDiffuse = bound(SurfaceMap::Diffuse);
        material.mEmissive = bound(SurfaceMap::Emissive);
        material.mEmissiveUnit = described->getUnit(SurfaceMap::Emissive);
        material.mEnvironment = bound(SurfaceMap::Environment);
        material.mEnvironmentColour = decodeColour(described->mEnvironmentColour);
        material.mDark = bound(SurfaceMap::Dark);
        material.mDarkUnit = described->getUnit(SurfaceMap::Dark);
        material.mNormal = bound(SurfaceMap::Normal);
        material.mSpecular = bound(SurfaceMap::Specular);
        material.mDetail = bound(SurfaceMap::Detail);
        material.mDetailUnit = described->getUnit(SurfaceMap::Detail);
        material.mDecal = bound(SurfaceMap::Decal);
        material.mDecalUnit = described->getUnit(SurfaceMap::Decal);

        // **The bump and the gloss maps only beside an environment map**, the one thing they change: a texture
        // held for a surface that never reads it is room taken for nothing.
        if (material.mEnvironment != sNoRow)
        {
            material.mBump = bound(SurfaceMap::Bump);
            material.mBumpUnit = described->getUnit(SurfaceMap::Bump);
            material.mBumpMatrix = described->mBumpMatrix;
            material.mBumpLuma = described->mBumpLuma;
            material.mGloss = bound(SurfaceMap::Gloss);
            material.mGlossUnit = described->getUnit(SurfaceMap::Gloss);
        }

        material.mAlphaTest = described->mAlphaTest;
        material.mAlphaMode = described->mAlphaMode;
        material.mBlend = described->mBlend;
        material.mVertexColour = described->mVertexColour;

        material.mTwoSided = described->mTwoSided;
        material.mLampLit = described->mLampLit;
        material.mGroundcover = described->mGroundcover;
        material.mOpacity = described->mOpacity;

        // Decoded here, because this is where the game's numbers enter the trace. A record's
        // colour is written in the space the artist saw and everything past this is light.
        material.mDiffuseColour = decodeColour(described->mDiffuseColour);

        material.mAmbientColour = decodeColour(described->mAmbientColour);

        // The multiplier is applied past the decode: it is a gain on the light and not a colour of
        // its own. Folded in because the game's own shader only ever uses their product.
        material.mEmissiveColour = decodeColour(described->mEmissiveColour) * described->mEmissiveMult;

        // The ambient the game overrides joins the glow, which is where the rasterizer's own sum
        // puts it: `objects.frag` adds `ambientColor * ambientLight` beside the emission and
        // multiplies the whole by the texture, and a white override makes that the material's
        // ambient colour whole. A lighting term and not a colour, so it takes the glow's scale.
        if (described->mAmbientOverride.has_value())
        {
            const osg::Vec3f overridden = decodeColour(*described->mAmbientOverride);
            const osg::Vec3f& ambient = *material.mAmbientColour;
            material.mEmissiveColour
                += osg::Vec3f(overridden.x() * ambient.x(), overridden.y() * ambient.y(), overridden.z() * ambient.z());
        }

        // **The heights the relief spans**, the reader's answer where it made one, and the walk over the
        // normal map's texels here where it made none. A map this cannot answer for is bounded by the
        // whole byte range, which bounds whatever it holds.
        if (described->mNormalHeight && material.mNormal != sNoRow && !material.isCutout())
        {
            const osg::Image* const normal = described->getTexture(SurfaceMap::Normal);
            const ImageFacts* const facts
                = reading.mNormalFacts.has_value() ? &*reading.mNormalFacts : takenFacts(normal);
            material.mRelief = facts != nullptr ? facts->mAlphaRange : AlphaRange{};
        }

        // Scaled about the middle of the texture, then offset, which is what `NifOsg` builds its
        // texture matrix from — so `(uv - 0.5) * scale + 0.5 + offset`, resolved here into the
        // `uv * xy + zw` the sampler takes, a unit at a time. Doing the arithmetic once on the host keeps two
        // multiplies and an add out of every texture fetch in the frame.
        material.mDiffuseUnit = described->getUnit(SurfaceMap::Diffuse);
        for (std::size_t unit = 0; unit < material.mUnitTransforms.size(); ++unit)
        {
            const UnitTransform& stated = described->mUnitTransforms[unit];
            material.mUnitTransforms[unit] = osg::Vec4f(stated.mScale.x(), stated.mScale.y(),
                0.5f * (1.0f - stated.mScale.x()) + stated.mOffset.x(),
                0.5f * (1.0f - stated.mScale.y()) + stated.mOffset.y());
        }

        // Last, and only for the surfaces the answer separates: the walk over a texture's texels is worth nothing to a
        // material that is opaque, tested, or has no diffuse map to read. Whether a blend is a pane or a cut, and a
        // pane a medium, is the texture's alpha, and a glow is asked of an additive sheet alone. The reading's answer
        // where one was made, the walk only where none was.
        if (material.isBlended() && material.mDiffuse != sNoRow)
        {
            if (const ImageFacts* const facts
                = reading.mDiffuseFacts.has_value() ? &*reading.mDiffuseFacts : takenFacts(diffuse);
                facts != nullptr)
                takeBlendFact(*facts, material);
        }

        return material;
    }

    void MaterialResolver::retire(Released& released)
    {
        mMaterials.retire(released, [this](HeldMaterial& held) { release(held); });

        // The walk's own hold on every image a material is read from, given back the same way.
        // Swept whatever the materials did, because a cached material's images go stale on the
        // frame after they arrived; what settles here is the animated materials.
        mTextureOf.retire(released, [this](HeldTexture& held) { release(held); });

        // What `animate` keeps. Swept beside everything else because it is keyed on a node the graph
        // can drop, and because a state set held past its node holds the textures in it alive too.
        mAnimated.retire(released, [&](const Animated& gone) {
            released.keep(gone.mStateSet);
            if (!gone.mFlipbooks.empty())
                mFlipbooks.release(gone.mFlipbooks);
            for (const osg::ref_ptr<SceneUtil::StateSetUpdater>& updater : gone.mUpdaters)
                released.keep(updater);
            for (const osg::ref_ptr<const osg::Callback>& callback : gone.mChains.mCallbacks)
                released.keep(callback);
        });
    }

    MaterialResolver::~MaterialResolver()
    {
        // The materials first, because what one wore is a hold on an entry of the images' map.
        mMaterials.clear([this](HeldMaterial& held) { release(held); });
        mTextureOf.clear([this](HeldTexture& held) { release(held); });
    }

    void MaterialResolver::release(HeldMaterial& held)
    {
        if (held.mWorn != sNoRow)
        {
            releaseWorn(mWorns[held.mWorn]);
            mWorns[held.mWorn] = Worn{};
            mFreeWorns.free(std::exchange(held.mWorn, sNoRow));
        }
        mScene.drop(std::move(held.mRow));
    }

    MaterialResolver::WornIndex MaterialResolver::takeWorn()
    {
        if (const WornIndex taken = mFreeWorns.take(); !taken.isNone())
            return taken;
        mWorns.push_back(Worn{});
        return WornIndex(static_cast<std::uint32_t>(mWorns.size() - 1));
    }

    void MaterialResolver::release(HeldTexture& held)
    {
        for (std::array<TextureHold, sTextureWrapCount>& slots : held.mSlots)
            for (TextureHold& slot : slots)
                mScene.drop(std::move(slot));
        for (HeldTexture::OtherPair& pair : held.mOtherPairs)
            mScene.drop(std::move(pair.mSlot));
        held.mOtherPairs.clear();
    }

}
