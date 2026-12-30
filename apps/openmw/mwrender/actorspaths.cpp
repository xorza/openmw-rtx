#include "actorspaths.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>

#include <osg/BlendFunc>
#include <osg/Group>
#include <osg/LineWidth>
#include <osg/StateSet>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/mechanicsmanager.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwmechanics/aipackage.hpp>
#include <apps/openmw/mwmechanics/aisequence.hpp>
#include <apps/openmw/mwmechanics/creaturestats.hpp>
#include <apps/openmw/mwworld/class.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/sceneutil/material.hpp>
#include <components/settings/values.hpp>

#include "navigationview.hpp"
#include "pathlines.hpp"
#include "vismask.hpp"

namespace MWRender {
namespace {
/// What a path is painted over the picture at: the chosen actor's, or anyone's where none is chosen, and the rest.
constexpr std::uint32_t sBright = 255;
constexpr std::uint32_t sPale = 120;

osg::ref_ptr<osg::StateSet> makeStateSet() {
    osg::ref_ptr<osg::StateSet> stateSet = new osg::StateSet;
    stateSet->setAttribute(
        new SceneUtil::Material({ .mVertexColorMode = SceneUtil::VertexColorModes::AmbientAndDiffuse })
    );
    stateSet->setAttributeAndModes(new osg::LineWidth());
    stateSet->setAttributeAndModes(new osg::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA));
    stateSet->setMode(GL_BLEND, osg::StateAttribute::ON);
    return stateSet;
}
} // namespace

ActorsPaths::ActorsPaths(osg::ref_ptr<osg::Group> root, Resource::SceneManager& sceneManager)
    : mRootNode(std::move(root))
    , mVertices(new osg::Vec3Array)
    , mColours(new osg::Vec4Array)
    , mLines(new osg::DrawArrays(osg::PrimitiveSet::LINES))
    , mGeometry(new osg::Geometry) {
    mGeometry->setNodeMask(Mask_Debug);
    mGeometry->setStateSet(makeStateSet());
    mGeometry->setUseDisplayList(false);
    mGeometry->setDataVariance(osg::Object::DYNAMIC);
    mGeometry->setCullingActive(false);
    mGeometry->setVertexArray(mVertices);
    mGeometry->setColorArray(mColours, osg::Array::BIND_PER_VERTEX);
    mGeometry->addPrimitiveSet(mLines);
    sceneManager.recreateShaders(mGeometry, "debug");
}

ActorsPaths::~ActorsPaths() {
    if (mShown) {
        mRootNode->removeChild(mGeometry);
    }
}

void ActorsPaths::update(const NavigationView& view) {
    const bool shown = view.mMesh || view.mEveryPath;
    if (shown != mShown) {
        mShown = shown;
        if (shown) {
            mRootNode->addChild(mGeometry);
        } else {
            mRootNode->removeChild(mGeometry);
        }
    }
    if (!shown) {
        return;
    }

    mVertices->clear();
    mColours->clear();
    mActors.clear();
    MWBase::Environment::get().getMechanicsManager()->getActorsInRange(
        MWBase::Environment::get().getWorld()->getPlayerPtr().getRefData().getPosition().asVec3(),
        static_cast<float>(Settings::game().mActorsProcessingRange), mActors
    );
    for (const MWWorld::Ptr& actor : mActors) {
        const ESM::RefNum number = actor.getCellRef().getRefNum();
        const bool chosen = view.mChosen == number;
        if (!view.mEveryPath && !chosen && std::ranges::find(view.mWalkers, number) == view.mWalkers.end()) {
            continue;
        }

        const MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
        const MWMechanics::AiSequence& packages = stats.getAiSequence();
        if (stats.isDead() || packages.isEmpty()) {
            continue;
        }
        const MWMechanics::PathFinder& path = packages.getActivePackage().getPathFinder();
        if (path.getAnswer().has_value()) {
            appendPathLines(
                actor.getRefData().getPosition().asVec3(), path.getPath(), *path.getAnswer(),
                chosen || !view.mChosen.has_value() ? sBright : sPale, *mVertices, *mColours
            );
        }
    }

    if (view.mMesh) {
        for (const PlannedPath& planned : view.mPlanned) {
            if (planned.mPath.getAnswer().has_value()) {
                appendPathLines(
                    planned.mFrom, planned.mPath.getPath(), *planned.mPath.getAnswer(), sPale, *mVertices, *mColours
                );
            }
        }
    }

    mVertices->dirty();
    mColours->dirty();
    mLines->setCount(static_cast<std::int32_t>(mVertices->size()));
    mLines->dirty();
}
} // namespace MWRender
