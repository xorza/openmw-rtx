#include "additivelayer.hpp"

#include <osg/BlendFunc>
#include <osg/StateSet>

#include "myguirendermanager.hpp"

namespace MyGUIPlatform
{

AdditiveLayer::AdditiveLayer() {
    mStateSet = new osg::StateSet;
    mStateSet->setAttributeAndModes(new osg::BlendFunc(osg::BlendFunc::SRC_ALPHA, osg::BlendFunc::ONE));
}

// Defined here, as an incomplete type cannot be deleted.
AdditiveLayer::~AdditiveLayer() = default;

void AdditiveLayer::renderToTarget(MyGUI::IRenderTarget* target, bool update) {
    auto& renderManager = static_cast<RenderManager&>(MyGUI::RenderManager::getInstance());

    renderManager.setInjectState(mStateSet.get());

    MyGUI::OverlappedLayer::renderToTarget(target, update);

    renderManager.setInjectState(nullptr);
}

} // namespace MyGUIPlatform
