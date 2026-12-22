#pragma once

#include <cstdint>
#include <optional>
#include <typeinfo>

#include <osg/CopyOp>
#include <osg/Node>
#include <osg/Object>
#include <osg/UserDataContainer>
#include <osg/observer_ptr>
#include <osg/ref_ptr>

#include "lampglow.hpp"
#include "lightmanager.hpp"

namespace SceneUtil
{
    /// What `addLight` leaves on the group it attaches a light inside: that every drawable under the
    /// group is the model of that light — a lantern's paper, a candle's flame mesh.
    ///
    /// **Why a renderer that bounces light needs to know.** The light already delivers what the model
    /// glows with, so also gathering the model's glow by a bounce would light the room twice.
    ///
    /// Kept among the node's user objects and not in its user data slot, which `StableIdentity` holds on
    /// the game's roots and the editor's tags hold on every node it hands `addLight`.
    class LampBody final : public osg::Object
    {
    public:
        LampBody() = default;

        LampBody(LightSource& light, const std::optional<float> glowRadius)
            : mLight(&light)
            , mGlowRadius(glowRadius)
        {
        }

        LampBody(const LampBody& copy, const osg::CopyOp& copyop = osg::CopyOp::SHALLOW_COPY)
            : osg::Object(copy, copyop)
            , mLight(copy.mLight)
            , mGlowRadius(copy.mGlowRadius)
        {
        }
        ~LampBody() override = default;
        LampBody& operator=(const LampBody&) = delete;

        META_Object(SceneUtil, LampBody)

        /// Marks `group` as the model of `light`, in place of the marker of a light hung there before.
        static void mark(osg::Node& group, LightSource& light)
        {
            const osg::ref_ptr<LampBody> marker = new LampBody(light, glowRadiusOf(group, anchorUnder(group, light)));
            osg::UserDataContainer& held = *group.getOrCreateUserDataContainer();
            const std::uint32_t at = indexIn(held);
            if (at < held.getNumUserObjects())
                held.setUserObject(at, marker);
            else
                held.addUserObject(marker);
        }

        /// The marker `node` carries, or null where it carries none.
        static const LampBody* find(const osg::Node& node)
        {
            const osg::UserDataContainer* held = node.getUserDataContainer();
            if (held == nullptr)
                return nullptr;

            const std::uint32_t at = indexIn(*held);
            if (at == held->getNumUserObjects())
                return nullptr;
            return static_cast<const LampBody*>(held->getUserObject(at));
        }

        /// The light this group is the model of, or null where it has gone: a light detached
        /// before its model leaves a marker naming nothing.
        const LightSource* getLight() const { return mLight.get(); }

        /// `glowRadiusOf` the model, measured where the light was hung.
        std::optional<float> getGlowRadius() const { return mGlowRadius; }

    private:
        /// Where among `held`'s user objects the marker is, or their count where it is none of them.
        /// An exact type test, as `StableIdentity::find` makes for the same reason.
        static std::uint32_t indexIn(const osg::UserDataContainer& held)
        {
            const std::uint32_t count = held.getNumUserObjects();
            for (std::uint32_t at = 0; at < count; ++at)
            {
                const osg::Object* object = held.getUserObject(at);
                if (object != nullptr && typeid(*object) == typeid(LampBody))
                    return at;
            }
            return count;
        }

        osg::observer_ptr<LightSource> mLight;
        std::optional<float> mGlowRadius;
    };
}
