#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/openmw/mwscript/locals.hpp>
#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/animationstate.hpp>
#include <components/misc/worldposition.hpp>

#include "customdata.hpp"

namespace SceneUtil
{
    class PositionAttitudeTransform;
}

namespace ESM
{
    class Script;
    class CellRef;
    struct ObjectState;
}

namespace ESM4
{
    struct ActorCharacter;
    struct Reference;
}

namespace MWLua
{
    class LocalScripts;
}

namespace MWWorld
{

    class CustomData;

    class RefData
    {
        osg::ref_ptr<SceneUtil::PositionAttitudeTransform> mBaseNode;

        MWScript::Locals mLocals;
        std::shared_ptr<MWLua::LocalScripts> mLuaScripts;
        /// The record's form of where the reference stands: its position narrowed from mWorldPosition, its rotation its
        /// own.
        ESM::Position mPosition;
        /// Where the reference stands in the world.
        Misc::WorldPosition mWorldPosition;
        ESM::AnimationState mAnimationState;
        std::unique_ptr<CustomData> mCustomData;
        std::uint32_t mFlags{};

        /// separate delete flag used for deletion by a content file
        /// @note not stored in the save game file.
        bool mDeletedByContentFile : 1 {};

        bool mEnabled : 1 {};

    public:
        bool mPhysicsPostponed : 1 {};

    private:
        bool mChanged : 1 {};

        void copy(const RefData& refData);

        void cleanup();

    public:
        RefData();

        /// @param cellRef Used to copy constant data such as position into this class where it can
        /// be altered without affecting the original data. This makes it possible
        /// to reset the position as the original data is still held in the CellRef
        explicit RefData(const ESM::CellRef& cellRef);
        explicit RefData(const ESM4::Reference& cellRef);
        explicit RefData(const ESM4::ActorCharacter& cellRef);

        RefData(const ESM::ObjectState& objectState, bool deletedByContentFile);
        ///< Ignores local variables and custom data (not enough context available here to
        /// perform these operations).

        RefData(const RefData& refData);
        RefData(RefData&& other) noexcept;

        ~RefData();

        void write(ESM::ObjectState& objectState, const ESM::RefId& scriptId = ESM::RefId()) const;
        ///< Ignores custom data (not enough context available here to
        /// perform this operations).

        RefData& operator=(const RefData& refData);
        RefData& operator=(RefData&& other) noexcept;

        /// Return base node (can be a null pointer).
        SceneUtil::PositionAttitudeTransform* getBaseNode();

        /// Return base node (can be a null pointer).
        const SceneUtil::PositionAttitudeTransform* getBaseNode() const;

        /// Set base node (can be a null pointer).
        void setBaseNode(osg::ref_ptr<SceneUtil::PositionAttitudeTransform> base);

        void setLocals(const ESM::Script& script);

        MWLua::LocalScripts* getLuaScripts() const { return mLuaScripts.get(); }
        void setLuaScripts(std::shared_ptr<MWLua::LocalScripts>&&);

        /// This flag is only used for content stack loading and will not be stored in the savegame.
        /// If the object was deleted by gameplay, then use setCount(0) instead.
        void setDeletedByContentFile(bool deleted);

        /// Returns true if the object was deleted by a content file.
        bool isDeletedByContentFile() const;

        MWScript::Locals& getLocals();

        /// Whether automatic execution of this object's local MWScript is enabled.
        bool isLocalScriptEnabled() const;

        /// Enable or pause automatic local MWScript execution, preserving its variables.
        /// @param enabled Whether to resume automatic execution when the object is active.
        void setLocalScriptEnabled(bool enabled);

        bool isEnabled() const;

        void enable();

        void disable();

        /// A position and a rotation as a record states them.
        void setPosition(const ESM::Position& pos);
        const ESM::Position& getPosition() const;

        /// A position computed at run time, which the record's is narrowed from.
        void setWorldPosition(const Misc::WorldPosition& position);
        const Misc::WorldPosition& getWorldPosition() const { return mWorldPosition; }

        /// A rotation alone, which leaves the world position as it is.
        void setRotation(const osg::Vec3f& rotation);

        void setCustomData(std::unique_ptr<CustomData>&& value) noexcept;
        ///< Set custom data (potentially replacing old custom data). The ownership of \a data is
        /// transferred to this.

        CustomData* getCustomData();
        ///< May return a 0-pointer. The ownership of the return data object is not transferred.

        const CustomData* getCustomData() const;

        bool hasCustomData() const;

        bool activate();

        bool onActivate();

        bool activateByScript();

        bool hasChanged() const;
        ///< Has this RefData changed since it was originally loaded?

        void setChanged(bool changed);
        ///< Explicitly set the modified flag. Setting to false prevents this object from being
        ///< written to save games (for objects originating from a content file).

        const ESM::AnimationState& getAnimationState() const;
        ESM::AnimationState& getAnimationState();
    };
}
