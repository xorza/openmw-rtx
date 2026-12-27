#include "templatewalk.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <osg/Drawable>
#include <osg/Matrixf>
#include <osg/Sequence>
#include <osg/StateSet>
#include <osg/Switch>
#include <osg/Transform>

#include <components/crashcatcher/crashnote.hpp>
#include <components/misc/constants.hpp>
#include <components/nifosg/autotransform.hpp>
#include <components/rtx/common/finite.hpp>
#include <components/rtx/containers/runs.hpp>
#include <components/rtx/mirror/reading/flipbook.hpp>
#include <components/rtx/mirror/reading/shading.hpp>
#include <components/rtx/mirror/reading/worlddescent.hpp>
#include <components/rtx/mirror/walk/materialresolver.hpp>
#include <components/rtx/scene/meshtable.hpp>

#include "modelmaterials.hpp"
#include "preparedmodel.hpp"

namespace Rtx
{
    namespace
    {
        /// The modes child `at` of a day-night switch is shown in: each of the game's where
        /// `DayNightCallback` picks it, and `Authored` where it is the child the file opens on.
        NightDayModes shownIn(const osg::Switch& branches, const std::uint32_t at)
        {
            NightDayModes shown{ .mBits = 0 };
            if (branches.getValue(at))
                shown = NightDayModes::only(NightDayMode::Authored);

            for (const NightDayMode mode :
                { NightDayMode::Default, NightDayMode::ExteriorNight, NightDayMode::InteriorDay })
            {
                const auto index = static_cast<std::uint32_t>(mode);
                if ((branches.getNumChildren() > index ? index : 0u) == at)
                    shown = shown | NightDayModes::only(mode);
            }

            return shown;
        }

        /// Notes why a drawable of `model` is left out, the first time the model leaves one.
        void refuse(PreparedModel& model, const std::string_view why)
        {
            if (model.mRefused.empty())
                model.mRefused.assign(why);
        }
    }

    TemplateWalk::TemplateWalk(const osg::StateSet* const above)
        : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
        , mAbove(above)
    {
    }

    void TemplateWalk::read(
        const osg::Node& root, const osg::Node::NodeMask mask, PreparedModel& into, ThreadContent& content)
    {
        mInto = &into;
        walk(root, mask, content);
    }

    void TemplateWalk::readMaterials(
        const osg::Node& root, const osg::Node::NodeMask mask, ModelMaterials& into, ThreadContent& content)
    {
        mInto = &into;
        walk(root, mask, content);
    }

    void TemplateWalk::walk(const osg::Node& root, const osg::Node::NodeMask mask, ThreadContent& content)
    {
        mContent = &content;
        mHere = osg::Matrix();
        mSinceTurn = osg::Matrix();
        mTurnPath.clear();
        mModes = NightDayModes{};
        mShading.clear();
        mFlipbooks.clear();
        if (mAbove != nullptr)
            mShading.push_back(Shading::under(mShading, *mAbove, {}, nullptr));
        setTraversalMask(mask);

        // OSG's visitor API is non-const throughout, and this walk writes nothing: the cast happens
        // once, here.
        const_cast<osg::Node&>(root).accept(*this);

        mContent = nullptr;
        mInto = {};
    }

    void TemplateWalk::takeMaterial(const osg::Drawable& drawable, ModelMaterials& into)
    {
        // What `take` reads a part of: a drawable of triangles, and none of lines or points.
        const DrawableRead read = readDrawable(drawable, mKinds.of(drawable), mShading);
        if (read.mGeometry == nullptr || read.mLines)
            return;

        const auto chained = static_cast<std::uint32_t>(into.mChains.size());
        MaterialResolver::chainOf(mShading, into.mChains);
        const Run chain{ .mOffset = chained, .mCount = static_cast<std::uint32_t>(into.mChains.size()) - chained };
        // A drawable under no state set is keyed by nothing, and the frame adopts no material for it.
        if (chain.mCount == 0)
            return;
        const std::span<const osg::StateSet* const> chains(into.mChains);
        // **A chain once**: a model's drawables stand under a handful of chains, and the frame keys a material on
        // its chain, so a second reading of one is a hold more on the same row.
        for (const Run& known : into.mChainOf)
            if (std::ranges::equal(known.in(chains), chain.in(chains)))
            {
                into.mChains.resize(chained);
                return;
            }
        into.mChainOf.push_back(chain);
        const MaterialReading& reading = into.mReadings.emplace_back(MaterialResolver::read(mShading, *mContent));
        into.mFlippedOf.push_back(takeFlipped(reading, into.mFlipped));
    }

    void TemplateWalk::pushShading(osg::Node& node, const osg::StateSet& stateSet)
    {
        std::array<Flipbook, sFlipbooksMost> found;
        const std::size_t count = mFlipbookFinder.find(node, found);
        const Run flipbooks{ .mOffset = static_cast<std::uint32_t>(mFlipbooks.size()),
            .mCount = static_cast<std::uint32_t>(count) };
        const std::span<const Flipbook> taken = std::span<const Flipbook>(found).first(count);
        mFlipbooks.insert(mFlipbooks.end(), taken.begin(), taken.end());

        mShading.push_back(Shading::under(mShading, stateSet, Shading::Controlled{ .mFlipbooks = flipbooks }, nullptr));
    }

    void TemplateWalk::popShading(const std::size_t links)
    {
        assert(links <= mShading.size() && "a chain taken back to more links than it has");
        std::uint32_t dropped = 0;
        for (const Shading& link : std::span<const Shading>(mShading).subspan(links))
            dropped += link.mFlipbooks.mCount;
        mFlipbooks.resize(mFlipbooks.size() - dropped);
        mShading.resize(links);
    }

    Run TemplateWalk::takeFlipped(const MaterialReading& reading, std::vector<FlippedMap>& into) const
    {
        if (!reading.mDescribed.has_value() || mFlipbooks.empty())
            return Run{};

        std::array<FlippedMap, sFlipbooksMost> flipped;
        const std::size_t count = flippedMaps(mShading, mFlipbooks, *reading.mDescribed, flipped);
        const Run run{ .mOffset = static_cast<std::uint32_t>(into.size()),
            .mCount = static_cast<std::uint32_t>(count) };
        const std::span<const FlippedMap> taken = std::span<const FlippedMap>(flipped).first(count);
        into.insert(into.end(), taken.begin(), taken.end());
        return run;
    }

    void TemplateWalk::apply(osg::Node& node)
    {
        // Left out as the frame's walk leaves it out, which says so where it is met.
        if (const osg::StateSet* own = node.getStateSet(); own != nullptr && drawsIntoDistortion(*own))
            return;

        const std::size_t held = mShading.size();

        if (const osg::StateSet* own = node.getStateSet())
            pushShading(node, *own);

        descend(node);

        popShading(held);
    }

    void TemplateWalk::apply(osg::Transform& node)
    {
        // The visitor goes with it, as the frame's walk hands itself over. A visitor that is not a cull visitor takes
        // the branch a null one would in every transform, an `AutoTransform` included, which stands here at the
        // rotation its file was authored with: **a billboard is a turn** the ring makes on every walk, toward the eye
        // the frame's walk turns the graph's to (`CellPlacer`), so what is below it is kept apart from what is above.
        const osg::Matrix above = mHere;
        const osg::Matrix sinceAbove = mSinceTurn;
        node.computeLocalToWorldMatrix(mHere, this);

        auto* const billboard = as<NifOsg::AutoTransform>(mKinds.of(node), NodeKind::Billboard, node);
        if (billboard != nullptr)
        {
            mTurnPath.push_back(PreparedTurn{ .mBillboard = billboard, .mAbove = osg::Matrixf(mSinceTurn) });
            mSinceTurn = osg::Matrix();
        }
        else
            node.computeLocalToWorldMatrix(mSinceTurn, this);

        apply(static_cast<osg::Node&>(node));

        if (billboard != nullptr)
            mTurnPath.pop_back();
        mSinceTurn = sinceAbove;
        mHere = above;
    }

    void TemplateWalk::apply(osg::Drawable& drawable)
    {
        if (const osg::StateSet* own = drawable.getStateSet(); own != nullptr && drawsIntoDistortion(*own))
            return;

        const std::size_t held = mShading.size();

        if (const osg::StateSet* own = drawable.getStateSet())
            pushShading(drawable, *own);

        if (ModelMaterials* const* const materials = std::get_if<ModelMaterials*>(&mInto))
            takeMaterial(drawable, **materials);
        else
            take(drawable, *std::get<PreparedModel*>(mInto));

        popShading(held);
    }

    void TemplateWalk::take(const osg::Drawable& drawable, PreparedModel& into)
    {
        // Under the model's own note, so a fault in a part's read, fold or split names the part.
        const Crash::NoteScope noted("reading the part \"{}\"", drawable.getName());
        const DrawableRead read = readDrawable(drawable, mKinds.of(drawable), mShading);
        if (read.mGeometry == nullptr)
            return;

        MeshReading reading;
        const Result<MeshRead, std::string> readMesh
            = mMeshes.read(mContent->mPreprocessor, read, modelOf(getNodePath()), reading);
        if (!readMesh.isOk())
        {
            refuse(into, readMesh.error());
            return;
        }
        if (readMesh.value() == MeshRead::Empty)
            return;

        // Here on the reader's thread, and not at the adoption, which is inside the frame's walk.
        if (const Result<void, std::string> fits = MeshTable::checkFits(reading.mArrays); !fits.isOk())
        {
            refuse(into, fits.error());
            return;
        }

        // **A place in the model that is not finite stands nothing**, as the frame's walk refuses one
        // (`SceneExtractor`): the reference's own the cell reader checks, and the product of the two is
        // what the top level is built from.
        if (!isFinite(osg::Matrixf(mHere)))
        {
            refuse(into, "its place is not a finite number");
            return;
        }

        if (into.mParts.size() == PreparedModel::sPartsMost)
        {
            refuse(into,
                "its parts past the " + std::to_string(PreparedModel::sPartsMost) + " a model stands are left out");
            return;
        }

        PreparedPart part;
        part.mDrawable = &drawable;
        part.mMaterial = MaterialResolver::read(mShading, *mContent);
        const auto chained = static_cast<std::uint32_t>(into.mChains.size());
        MaterialResolver::chainOf(mShading, into.mChains);
        part.mChain = Run{ .mOffset = chained, .mCount = static_cast<std::uint32_t>(into.mChains.size()) - chained };
        part.mFlipped = takeFlipped(part.mMaterial, into.mFlipped);
        part.mLocal = osg::Matrixf(mHere);
        part.mClockwise = clockwiseThrough(mShading);
        part.mModes = mModes;
        if (!mTurnPath.empty())
        {
            const auto turned = static_cast<std::uint32_t>(into.mTurns.size());
            into.mTurns.insert(into.mTurns.end(), mTurnPath.begin(), mTurnPath.end());
            part.mTurns
                = PartTurns{ .mTurns = Run{ .mOffset = turned, .mCount = static_cast<std::uint32_t>(mTurnPath.size()) },
                      .mBelow = osg::Matrixf(mSinceTurn) };
        }
        into.mEmits = into.mEmits || (part.mMaterial.mDescribed.has_value() && part.mMaterial.mDescribed->emits());

        part.mRuns = into.mStreams.append(reading.mArrays, reading.mShape);

        into.mParts.push_back(std::move(part));
    }

    /// The frame the sequence stands on, and no step: a template's clock is nobody's to run, so what a distant fire
    /// shows is the frame its file was authored to open on, as the rasterizer's paging shows it. A day-night switch is
    /// the other way round: every branch, because the ring is told the mode and the template never is.
    void TemplateWalk::descend(osg::Node& node)
    {
        osg::Switch* const branches = node.asSwitch();
        if (branches == nullptr || branches->getName() != Constants::NightDayLabel)
        {
            descendInWorld(node, mKinds.of(node), *this, [](osg::Sequence&) {}, [](std::uint32_t) {});
            return;
        }

        const NightDayModes above = mModes;
        for (std::uint32_t at = 0; at < branches->getNumChildren(); ++at)
        {
            // A branch no mode shows — past the third, and not the one the file opens on — would
            // be read to stand never.
            mModes = above & shownIn(*branches, at);
            if (!mModes.isNone())
                branches->getChild(at)->accept(*this);
        }
        mModes = above;
    }
}
