#pragma once

#include <cstdint>

#include <apps/openmw/mwworld/cellstore.hpp> // for Doors
#include <components/esm3/loadpgrd.hpp>

#include "aitemporarybase.hpp"
#include "aitimer.hpp"
#include "movement.hpp"
#include "typedaipackage.hpp"

namespace ESM
{
namespace AiSequence
{
struct AiCombat;
}
} // namespace ESM

namespace MWMechanics
{
class Action;

/// \brief This class holds the variables AiCombat needs which are deleted if the package becomes inactive.
struct AiCombatStorage : AiTemporaryBase
{
    float mAttackCooldown = 0.0f;
    AiReactionTimer mReaction;
    float mTimerCombatMove = 0.0f;
    bool mReadyToAttack = false;
    bool mShouldApproach{ true };
    bool mAttack = false;
    float mAttackRange = 0.0f;
    bool mCombatMove = false;
    bool mRotateMove = false;
    const MWWorld::CellStore* mCell = nullptr;
    std::unique_ptr<Action> mCurrentAction;
    float mActionCooldown = 0.0f;
    float mStrength = 0.0f;
    bool mForceNoShortcut = false;
    ESM::Position mShortcutFailPos;
    MWMechanics::Movement mMovement;

    enum FleeState
    {
        FleeState_None,
        FleeState_Idle,
        FleeState_RunBlindly,
        FleeState_RunToDestination
    };

    FleeState mFleeState = FleeState_None;
    bool mLOS = false;
    float mUpdateLOSTimer = 0.0f;
    float mFleeBlindRunTimer = 0.0f;
    ESM::Pathgrid::Point mFleeDest;

    bool mUseCustomDestination = false;
    osg::Vec3f mCustomDestination;

    AiCombatStorage();

    void startCombatMove(
        bool isDistantCombat,
        float distToTarget,
        float rangeAttack,
        const MWWorld::Ptr& actor,
        const MWWorld::Ptr& target
    );
    void updateCombatMove(float duration);
    void stopCombatMove();
    void startAttackIfReady(
        const MWWorld::Ptr& actor,
        CharacterController& characterController,
        const ESM::Weapon* weapon,
        bool distantCombat
    );
    void updateAttack(const MWWorld::Ptr& actor, CharacterController& characterController);
    void stopAttack();

    void startFleeing();
    void stopFleeing();
    bool isFleeing() const;
};

/// \brief Causes the actor to fight another actor
class AiCombat final : public TypedAiPackage<AiCombat>
{
public:
    /// Constructor
    /** \param actor Actor to fight **/
    explicit AiCombat(const MWWorld::Ptr& actor);

    explicit AiCombat(const ESM::AiSequence::AiCombat* combat);

    void init();

    bool execute(
        const MWWorld::Ptr& actor,
        CharacterController& characterController,
        AiState& state,
        float duration
    ) override;

    static constexpr AiPackageTypeId getTypeId() { return AiPackageTypeId::Combat; }

    static constexpr Options makeDefaultOptions() {
        AiPackage::Options options;
        options.mPriority = 1;
        options.mCanCancel = false;
        options.mShouldCancelPreviousAi = false;
        return options;
    }

    /// Return the combat target if it is an actor, otherwise an empty Ptr.
    MWWorld::Ptr getTarget() const override;

    void writeState(ESM::AiSequence::AiSequence& sequence) const override;

private:
    /// Returns true if combat should end
    bool attack(
        const MWWorld::Ptr& actor,
        const MWWorld::Ptr& target,
        AiCombatStorage& storage,
        CharacterController& characterController
    );

    void updateLOS(const MWWorld::Ptr& actor, const MWWorld::Ptr& target, float duration, AiCombatStorage& storage);

    void updateFleeing(
        const MWWorld::Ptr& actor,
        const MWWorld::Ptr& target,
        float duration,
        MWWorld::MovementDirectionFlags supportedMovementDirections,
        AiCombatStorage& storage
    );

    /// Transfer desired movement (from AiCombatStorage) to Actor
    void updateActorsMovement(const MWWorld::Ptr& actor, float duration, AiCombatStorage& storage);
    void rotateActorOnAxis(
        const MWWorld::Ptr& actor,
        std::int32_t axis,
        MWMechanics::Movement& actorMovementSettings,
        AiCombatStorage& storage
    );
};

} // namespace MWMechanics
