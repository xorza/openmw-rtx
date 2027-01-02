#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include <components/esm/refid.hpp>
#include <components/esm3/loadskil.hpp>

namespace ESM {
struct EffectList;
struct ENAMstruct;
struct Enchantment;
struct IndexedENAMstruct;
struct Ingredient;
struct MagicEffect;
struct Potion;
struct Spell;
} // namespace ESM

namespace MWWorld {
class Ptr;
}

namespace MWMechanics {
enum class EffectCostMethod {
    GameSpell,
    PlayerSpell,
    GameEnchantment,
    GamePotion,
};

/// The statics a magic effect shows, by the moment: its own, or the game's default where it names none.
struct EffectStatics {
    ESM::RefId mCasting;
    ESM::RefId mBolt;
    ESM::RefId mHit;
    ESM::RefId mArea;
};

EffectStatics getEffectStatics(const ESM::MagicEffect& effect);

/// The statics of magic that the engine names and no record does, those effects stand by default on among them. Content
/// may lack any.
std::span<const std::string_view> getEngineStatics();

float calcEffectCost(
    const ESM::ENAMstruct& effect,
    const ESM::MagicEffect* magicEffect = nullptr,
    const EffectCostMethod method = EffectCostMethod::GameSpell
);
std::int32_t calcSpellCost(const ESM::Spell& spell);

std::int32_t getEffectiveEnchantmentCastCost(float castCost, const MWWorld::Ptr& actor);
std::int32_t getEffectiveEnchantmentCastCost(const ESM::Enchantment& enchantment, const MWWorld::Ptr& actor);
std::int32_t getEnchantmentCharge(const ESM::Enchantment& enchantment);

std::int32_t getPotionValue(const ESM::Potion& potion);
std::optional<ESM::IndexedENAMstruct> getIngredientEffect(const ESM::Ingredient* ingredient, std::uint32_t index);
std::optional<ESM::EffectList> rollIngredientEffect(MWWorld::Ptr caster, const ESM::Ingredient* ingredient);

/**
 * @param spell spell to cast
 * @param actor calculate spell success chance for this actor (depends on actor's skills)
 * @param effectiveSchool the spell's effective school (relevant for skill progress) will be written here
 * @param cap cap the result to 100%?
 * @param checkMagicka check magicka?
 * @note actor can be an NPC or a creature
 * @return success chance from 0 to 100 (in percent), if cap=false then chance above 100 may be returned.
 */
float calcSpellBaseSuccessChance(const ESM::Spell* spell, const MWWorld::Ptr& actor, ESM::RefId* effectiveSchool);
float getSpellSuccessChance(
    const ESM::Spell* spell,
    const MWWorld::Ptr& actor,
    ESM::RefId* effectiveSchool = nullptr,
    bool cap = true,
    bool checkMagicka = true
);
float getSpellSuccessChance(
    const ESM::RefId& spellId,
    const MWWorld::Ptr& actor,
    ESM::RefId* effectiveSchool = nullptr,
    bool cap = true,
    bool checkMagicka = true
);

ESM::RefId getSpellSchool(const ESM::RefId& spellId, const MWWorld::Ptr& actor);
ESM::RefId getSpellSchool(const ESM::Spell* spell, const MWWorld::Ptr& actor);

/// Get whether or not the given spell contributes to skill progress.
bool spellIncreasesSkill(const ESM::Spell* spell);
bool spellIncreasesSkill(const ESM::RefId& spellId);
} // namespace MWMechanics
