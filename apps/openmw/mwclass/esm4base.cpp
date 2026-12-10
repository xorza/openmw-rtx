#include "esm4base.hpp"

#include <cmath>
#include <cstdint>

#include <MyGUI_TextIterator.h>
#include <MyGUI_UString.h>

#include <apps/openmw/mwbase/soundmanager.hpp>
#include <apps/openmw/mwgui/tooltips.hpp>
#include <apps/openmw/mwphysics/physicssystem.hpp>
#include <apps/openmw/mwrender/objects.hpp>
#include <apps/openmw/mwrender/renderinginterface.hpp>
#include <apps/openmw/mwrender/vismask.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm4/loadacti.hpp>
#include <components/esm4/loadligh.hpp>
#include <components/esm4/loadmstt.hpp>
#include <components/esm4/loadterm.hpp>
#include <components/sceneutil/positionattitudetransform.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWClass
{
    namespace
    {
        bool isSpeedTree(VFS::Path::NormalizedView model)
        {
            constexpr VFS::Path::ExtensionView spt("spt");
            return model.extension() == spt;
        }
    }

    void ESM4Impl::insertObjectRendering(
        const MWWorld::Ptr& ptr, const std::string& model, MWRender::RenderingInterface& renderingInterface)
    {
        if (!model.empty())
        {
            renderingInterface.getObjects().insertModel(ptr, model);
            ptr.getRefData().getBaseNode()->setNodeMask(MWRender::Mask_Static);
        }
    }

    void ESM4Impl::insertObjectPhysics(
        const MWWorld::Ptr& ptr, const std::string& model, const osg::Quat& rotation, MWPhysics::PhysicsSystem& physics)
    {
        physics.addObject(ptr, VFS::Path::toNormalized(model), rotation, MWPhysics::CollisionType_World);
    }

    MWGui::ToolTipInfo ESM4Impl::getToolTipInfo(std::string_view name, std::int32_t count)
    {
        MWGui::ToolTipInfo info;
        info.caption = MyGUI::TextIterator::toTagsString(MyGUI::UString(name)) + MWGui::ToolTips::getCountString(count);
        return info;
    }

    osg::Vec3f ESM4Impl::getTreeModelScale(const ESM4::Tree& tree)
    {
        if (!isSpeedTree(tree.mModel.getNormalized()))
            return osg::Vec3f(1.f, 1.f, 1.f);
        // A missing or broken BNAM would give a degenerate transform and divide paging's LOD distances by zero
        const auto isValid = [](float v) { return std::isfinite(v) && v > 0.f; };
        if (!isValid(tree.mBillboardWidth) || !isValid(tree.mBillboardHeight))
            return osg::Vec3f(1.f, 1.f, 1.f);
        return osg::Vec3f(tree.mBillboardWidth, tree.mBillboardWidth, tree.mBillboardHeight);
    }

    void ESM4Tree::adjustScale(const MWWorld::ConstPtr& ptr, osg::Vec3f& scale, bool rendering) const
    {
        if (rendering)
            scale = osg::componentMultiply(scale, ESM4Impl::getTreeModelScale(*ptr.get<ESM4::Tree>()->mBase));
    }

    ESM::FormId ESM4Impl::getLoopingSound(const ESM4::Activator& record)
    {
        return record.mLoopingSound;
    }

    ESM::FormId ESM4Impl::getLoopingSound(const ESM4::Light& record)
    {
        if (record.mData.flags & ESM4::Light::OffDefault)
            return {};
        return record.mSound;
    }

    ESM::FormId ESM4Impl::getLoopingSound(const ESM4::MovableStatic& record)
    {
        return record.mLoopingSound;
    }

    ESM::FormId ESM4Impl::getLoopingSound(const ESM4::Terminal& record)
    {
        return record.mLoopingSound;
    }

    void ESM4Impl::playLoopingSound(const MWWorld::Ptr& ptr, ESM::FormId soundId)
    {
        MWBase::SoundManager& sounds = *MWBase::Environment::get().getSoundManager();
        const ESM::RefId id(soundId);
        if (soundId.isZeroOrUnset() || !sounds.isESM4SoundLooping(id))
            return;
        sounds.playSound3D(ptr, id, 1.f, 1.f, MWSound::Type::Sfx, MWSound::PlayMode::Loop);
    }
}
