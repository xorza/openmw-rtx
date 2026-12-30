#include "actorspaths.hpp"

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

#include "pathlines.hpp"
#include "vismask.hpp"

namespace MWRender {
namespace {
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

ActorsPaths::ActorsPaths(osg::ref_ptr<osg::Group> root, Resource::SceneManager& sceneManager, bool enabled)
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

    if (enabled) {
        toggle();
    }
}

ActorsPaths::~ActorsPaths() {
    if (mEnabled) {
        toggle();
    }
}

bool ActorsPaths::toggle() {
    mEnabled = !mEnabled;
    if (mEnabled) {
        mRootNode->addChild(mGeometry);
    } else {
        mRootNode->removeChild(mGeometry);
    }
    return mEnabled;
}

void ActorsPaths::update() {
    if (!mEnabled) {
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
        const MWMechanics::CreatureStats& stats = actor.getClass().getCreatureStats(actor);
        const MWMechanics::AiSequence& packages = stats.getAiSequence();
        if (stats.isDead() || packages.isEmpty()) {
            continue;
        }
        const MWMechanics::PathFinder& path = packages.getActivePackage().getPathFinder();
        if (path.getAnswer().has_value()) {
            appendPathLines(
                actor.getRefData().getPosition().asVec3(), path.getPath(), *path.getAnswer(), *mVertices, *mColours
            );
        }
    }

    mVertices->dirty();
    mColours->dirty();
    mLines->setCount(static_cast<std::int32_t>(mVertices->size()));
    mLines->dirty();
}
} // namespace MWRender
