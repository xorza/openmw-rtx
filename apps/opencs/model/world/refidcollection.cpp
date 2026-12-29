#include "refidcollection.hpp"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <stdexcept>

#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadalch.hpp>
#include <components/esm3/loadarmo.hpp>
#include <components/esm3/loadclot.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loadlevlist.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadlock.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadprob.hpp>
#include <components/esm3/loadrepa.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/loadweap.hpp>

#include "columnbase.hpp"
#include "columns.hpp"
#include "nestedcoladapterimp.hpp" // IWYU pragma: keep: the adapters whole, which the collection's templates instantiate
#include "nestedtablewrapper.hpp"
#include "record.hpp"
#include "refidadapter.hpp"
#include "refidadapterimp.hpp"
#include "refiddata.hpp"
#include "variantconversion.hpp"

CSMWorld::RefIdColumn::RefIdColumn(
    std::int32_t columnId,
    Display displayType,
    std::int32_t flag,
    bool editable,
    bool userEditable
)
    : NestableColumn(columnId, displayType, flag)
    , mEditable(editable)
    , mUserEditable(userEditable) {}

bool CSMWorld::RefIdColumn::isEditable() const {
    return mEditable;
}

std::vector<CSMWorld::UniversalId::Type> CSMWorld::RefIdColumn::getRecordTypes() const {
    return mRecordTypes;
}

void CSMWorld::RefIdColumn::addRecordType(UniversalId::Type type) {
    mRecordTypes.push_back(type);
}

bool CSMWorld::RefIdColumn::isUserEditable() const {
    return mUserEditable;
}

const CSMWorld::RefIdAdapter& CSMWorld::RefIdCollection::findAdapter(UniversalId::Type type) const {
    const auto iter = mAdapters.find(type);

    if (iter == mAdapters.end()) {
        throw std::logic_error("unsupported type in RefIdCollection");
    }

    return *iter->second;
}

CSMWorld::RefIdCollection::RefIdCollection(const IdCollection<ESM::MagicEffect>& magicEffects) {
    using enum Columns::ColumnId;
    using enum ColumnBase::Display;
    using enum ColumnBase::Flags;

    BaseColumns baseColumns;

    baseColumns.mId = addColumn(ColumnId_Id, Display_Id, Flag_Table | Flag_Dialogue, false, false);
    baseColumns.mModified
        = addColumn(ColumnId_Modification, Display_RecordState, Flag_Table | Flag_Dialogue, true, false);
    baseColumns.mType = addColumn(ColumnId_RecordType, Display_RefRecordType, Flag_Table | Flag_Dialogue, false, false);
    baseColumns.mBlocked
        = addColumn(ColumnId_Blocked, Display_Boolean, Flag_Table | Flag_Dialogue | Flag_Dialogue_Refresh);

    ModelColumns modelColumns(baseColumns);

    modelColumns.mPersistence = addColumn(ColumnId_Persistent, Display_Boolean);
    modelColumns.mModel = addColumn(ColumnId_Model, Display_Mesh);

    NameColumns nameColumns(modelColumns);

    // Only items that can be placed in a container have the 32 character limit, but enforce
    // that for all referenceable types for now.
    nameColumns.mName = addColumn(ColumnId_Name, Display_String32);
    nameColumns.mScript = addColumn(ColumnId_Script, Display_Script);

    InventoryColumns inventoryColumns(nameColumns);

    inventoryColumns.mIcon = addColumn(ColumnId_Icon, Display_Icon);
    inventoryColumns.mWeight = addColumn(ColumnId_Weight, Display_Float);
    inventoryColumns.mValue = addColumn(ColumnId_GoldValue, Display_Integer);

    IngredientColumns ingredientColumns(inventoryColumns);
    const std::int32_t ingredientEffects = getColumns();
    ingredientColumns.mEffects = addColumn(ColumnId_EffectList, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> ingredientEffectsMap;
    ingredientEffectsMap.insert(
        std::make_pair(UniversalId::Type_Ingredient, new IngredEffectRefIdAdapter(magicEffects))
    );
    mNestedAdapters.emplace_back(&mColumns.back(), ingredientEffectsMap);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_EffectId, Display_IngredEffectId);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_Skill, Display_EffectSkill);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_Attribute, Display_EffectAttribute);

    // nested table
    PotionColumns potionColumns(inventoryColumns);
    potionColumns.mEffects = addColumn(
        ColumnId_EffectList, Display_NestedHeader,
        Flag_Dialogue
    ); // see refidadapterimp.hpp
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> effectsMap;
    effectsMap.insert(
        std::make_pair(
            UniversalId::Type_Potion, new EffectsRefIdAdapter<ESM::Potion>(UniversalId::Type_Potion, magicEffects)
        )
    );
    mNestedAdapters.emplace_back(&mColumns.back(), effectsMap);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_EffectId, Display_EffectId);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_Skill, Display_EffectSkill);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_Attribute, Display_EffectAttribute);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_EffectRange, Display_EffectRange);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_EffectArea, Display_String);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_Duration, Display_Integer); // reuse from light
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_MinMagnitude, Display_Integer);
    mColumns.back().addColumn<NestedChildColumn>(ColumnId_MaxMagnitude, Display_Integer);

    EnchantableColumns enchantableColumns(inventoryColumns);

    enchantableColumns.mEnchantment = addColumn(ColumnId_Enchantment, Display_Enchantment);
    enchantableColumns.mEnchantmentPoints = addColumn(ColumnId_EnchantmentPoints, Display_Integer);

    ToolColumns toolsColumns(inventoryColumns);

    toolsColumns.mQuality = addColumn(ColumnId_Quality, Display_Float);
    toolsColumns.mUses = addColumn(ColumnId_Charges, Display_Integer);

    ActorColumns actorsColumns(nameColumns);

    actorsColumns.mHello = addColumn(ColumnId_AiHello, Display_UnsignedInteger16);
    actorsColumns.mFlee = addColumn(ColumnId_AiFlee, Display_UnsignedInteger8);
    actorsColumns.mFight = addColumn(ColumnId_AiFight, Display_UnsignedInteger8);
    actorsColumns.mAlarm = addColumn(ColumnId_AiAlarm, Display_UnsignedInteger8);

    // Nested table
    actorsColumns.mInventory = addColumn(ColumnId_ActorInventory, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> inventoryMap;
    inventoryMap.insert(
        std::make_pair(UniversalId::Type_Npc, new NestedInventoryRefIdAdapter<ESM::NPC>(UniversalId::Type_Npc))
    );
    inventoryMap.insert(
        std::make_pair(
            UniversalId::Type_Creature, new NestedInventoryRefIdAdapter<ESM::Creature>(UniversalId::Type_Creature)
        )
    );
    mNestedAdapters.emplace_back(&mColumns.back(), inventoryMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_InventoryItemId, Display_Referenceable);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_ItemCount, Display_Integer);

    // Nested table
    actorsColumns.mSpells = addColumn(ColumnId_SpellList, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> spellsMap;
    spellsMap.insert(
        std::make_pair(UniversalId::Type_Npc, new NestedSpellRefIdAdapter<ESM::NPC>(UniversalId::Type_Npc))
    );
    spellsMap.insert(
        std::make_pair(
            UniversalId::Type_Creature, new NestedSpellRefIdAdapter<ESM::Creature>(UniversalId::Type_Creature)
        )
    );
    mNestedAdapters.emplace_back(&mColumns.back(), spellsMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_SpellId, Display_Spell);

    // Nested table
    actorsColumns.mDestinations = addColumn(ColumnId_NpcDestinations, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> destMap;
    destMap.insert(
        std::make_pair(UniversalId::Type_Npc, new NestedTravelRefIdAdapter<ESM::NPC>(UniversalId::Type_Npc))
    );
    destMap.insert(
        std::make_pair(
            UniversalId::Type_Creature, new NestedTravelRefIdAdapter<ESM::Creature>(UniversalId::Type_Creature)
        )
    );
    mNestedAdapters.emplace_back(&mColumns.back(), destMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_DestinationCell, Display_Cell);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PosX, Display_Float);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PosY, Display_Float);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PosZ, Display_Float);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_RotX, Display_Double);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_RotY, Display_Double);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_RotZ, Display_Double);

    // Nested table
    actorsColumns.mAiPackages = addColumn(ColumnId_AiPackageList, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> aiMap;
    aiMap.insert(std::make_pair(UniversalId::Type_Npc, new ActorAiRefIdAdapter<ESM::NPC>(UniversalId::Type_Npc)));
    aiMap.insert(
        std::make_pair(UniversalId::Type_Creature, new ActorAiRefIdAdapter<ESM::Creature>(UniversalId::Type_Creature))
    );
    mNestedAdapters.emplace_back(&mColumns.back(), aiMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_AiPackageType, Display_AiPackageType);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_AiWanderDist, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_AiDuration, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_AiWanderToD, Display_Integer);

    mColumns.back().addColumn<RefIdColumn>(ColumnId_Idle2, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Idle3, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Idle4, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Idle5, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Idle6, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Idle7, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Idle8, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Idle9, Display_Integer);

    mColumns.back().addColumn<RefIdColumn>(ColumnId_AiWanderRepeat, Display_Boolean);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_AiActivateName, Display_String32);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_AiTargetId, Display_String32);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_AiTargetCell, Display_String);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PosX, Display_Float);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PosY, Display_Float);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PosZ, Display_Float);

    static const struct
    {
        std::int32_t mName;
        std::uint32_t mFlag;
    } sServiceTable[] = { { ColumnId_BuysWeapons, ESM::NPC::Weapon }, { ColumnId_BuysArmor, ESM::NPC::Armor },
        { ColumnId_BuysClothing, ESM::NPC::Clothing }, { ColumnId_BuysBooks, ESM::NPC::Books },
        { ColumnId_BuysIngredients, ESM::NPC::Ingredients }, { ColumnId_BuysLockpicks, ESM::NPC::Picks },
        { ColumnId_BuysProbes, ESM::NPC::Probes }, { ColumnId_BuysLights, ESM::NPC::Lights },
        { ColumnId_BuysApparati, ESM::NPC::Apparatus }, { ColumnId_BuysRepairItems, ESM::NPC::RepairItem },
        { ColumnId_BuysMiscItems, ESM::NPC::Misc }, { ColumnId_BuysPotions, ESM::NPC::Potions },
        { ColumnId_BuysMagicItems, ESM::NPC::MagicItems }, { ColumnId_SellsSpells, ESM::NPC::Spells },
        { ColumnId_Trainer, ESM::NPC::Training }, { ColumnId_Spellmaking, ESM::NPC::Spellmaking },
        { ColumnId_EnchantingService, ESM::NPC::Enchanting }, { ColumnId_RepairService, ESM::NPC::Repair }, { -1, 0 } };

    for (std::int32_t i = 0; sServiceTable[i].mName != -1; ++i) {
        mColumns.emplace_back(sServiceTable[i].mName, Display_Boolean);
        actorsColumns.mServices.insert(std::make_pair(&mColumns.back(), sServiceTable[i].mFlag));
    }

    const auto* autoCalc
        = addColumn(ColumnId_AutoCalc, Display_Boolean, Flag_Table | Flag_Dialogue | Flag_Dialogue_Refresh);

    const auto* apparatusType = addColumn(ColumnId_ApparatusType, Display_ApparatusType);
    const auto* armorType = addColumn(ColumnId_ArmorType, Display_ArmorType);
    const auto* health = addColumn(ColumnId_Health, Display_Integer);
    const auto* armor = addColumn(ColumnId_ArmorValue, Display_Integer);
    const auto* bookType = addColumn(ColumnId_BookType, Display_BookType);
    const auto* skill = addColumn(ColumnId_Skill, Display_SkillId);
    const auto* text = addColumn(ColumnId_Text, Display_LongString);
    const auto* clothingType = addColumn(ColumnId_ClothingType, Display_ClothingType);
    const auto* weightCapacity = addColumn(ColumnId_WeightCapacity, Display_Float);
    const auto* organic = addColumn(ColumnId_OrganicContainer, Display_Boolean);
    const auto* respawn = addColumn(ColumnId_Respawn, Display_Boolean);

    // Nested table
    const auto* content = addColumn(ColumnId_ContainerContent, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> contMap;
    contMap.insert(
        std::make_pair(
            UniversalId::Type_Container, new NestedInventoryRefIdAdapter<ESM::Container>(UniversalId::Type_Container)
        )
    );
    mNestedAdapters.emplace_back(&mColumns.back(), contMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_InventoryItemId, Display_Referenceable);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_ItemCount, Display_Integer);

    CreatureColumns creatureColumns(actorsColumns);

    creatureColumns.mType = addColumn(ColumnId_CreatureType, Display_CreatureType);
    creatureColumns.mScale = addColumn(ColumnId_Scale, Display_Float);
    creatureColumns.mOriginal = addColumn(ColumnId_ParentCreature, Display_Creature);

    static const struct
    {
        std::int32_t mName;
        std::uint32_t mFlag;
    } sCreatureFlagTable[]
        = { { ColumnId_Biped, ESM::Creature::Bipedal }, { ColumnId_HasWeapon, ESM::Creature::Weapon },
              { ColumnId_Swims, ESM::Creature::Swims }, { ColumnId_Flies, ESM::Creature::Flies },
              { ColumnId_Walks, ESM::Creature::Walks }, { ColumnId_Essential, ESM::Creature::Essential }, { -1, 0 } };

    // for re-use in NPC records
    const RefIdColumn* essential = nullptr;

    for (std::int32_t i = 0; sCreatureFlagTable[i].mName != -1; ++i) {
        mColumns.emplace_back(sCreatureFlagTable[i].mName, Display_Boolean);
        creatureColumns.mFlags.insert(std::make_pair(&mColumns.back(), sCreatureFlagTable[i].mFlag));

        switch (sCreatureFlagTable[i].mFlag) {
            case ESM::Creature::Essential:
                essential = &mColumns.back();
                break;
            default:
                break;
        }
    }

    mColumns.emplace_back(ColumnId_BloodType, Display_BloodType);
    // For re-use in NPC records.
    const RefIdColumn* bloodType = &mColumns.back();
    creatureColumns.mBloodType = bloodType;

    creatureColumns.mFlags.insert(std::make_pair(respawn, ESM::Creature::Respawn));

    // Nested table
    creatureColumns.mAttributes = addColumn(ColumnId_CreatureAttributes, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> creaAttrMap;
    creaAttrMap.insert(std::make_pair(UniversalId::Type_Creature, new CreatureAttributesRefIdAdapter()));
    mNestedAdapters.emplace_back(&mColumns.back(), creaAttrMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Attribute, Display_Attribute, false, false);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_AttributeValue, Display_Integer);

    // Nested table
    creatureColumns.mAttacks = addColumn(ColumnId_CreatureAttack, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> attackMap;
    attackMap.insert(std::make_pair(UniversalId::Type_Creature, new CreatureAttackRefIdAdapter()));
    mNestedAdapters.emplace_back(&mColumns.back(), attackMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_CreatureAttack, Display_Integer, false, false);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_MinAttack, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_MaxAttack, Display_Integer);

    // Nested list
    const std::int32_t creatureMisc = getColumns();
    creatureColumns.mMisc = addColumn(ColumnId_CreatureMisc, Display_NestedHeader, Flag_Dialogue | Flag_Dialogue_List);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> creaMiscMap;
    creaMiscMap.insert(std::make_pair(UniversalId::Type_Creature, new CreatureMiscRefIdAdapter()));
    mNestedAdapters.emplace_back(&mColumns.back(), creaMiscMap);
    mColumns.back().addColumn<RefIdColumn>(
        ColumnId_Level, Display_Integer, Flag_Table | Flag_Dialogue | Flag_Dialogue_Refresh
    );
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Health, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Mana, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Fatigue, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_SoulPoints, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_CombatState, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_MagicState, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_StealthState, Display_Integer);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Gold, Display_Integer);

    const RefIdColumn* openSound = addColumn(ColumnId_OpenSound, Display_Sound);

    const RefIdColumn* closeSound = addColumn(ColumnId_CloseSound, Display_Sound);

    LightColumns lightColumns(inventoryColumns);

    lightColumns.mTime = addColumn(ColumnId_Duration, Display_Integer);

    lightColumns.mRadius = addColumn(ColumnId_Radius, Display_Integer);

    lightColumns.mColor = addColumn(ColumnId_Colour, Display_Colour);

    lightColumns.mSound = addColumn(ColumnId_Sound, Display_Sound);

    lightColumns.mEmitterType = addColumn(ColumnId_EmitterType, Display_EmitterType);

    static const struct
    {
        std::int32_t mName;
        std::uint32_t mFlag;
    } sLightFlagTable[] = { { ColumnId_Dynamic, ESM::Light::Dynamic }, { ColumnId_Portable, ESM::Light::Carry },
        { ColumnId_NegativeLight, ESM::Light::Negative }, { ColumnId_Fire, ESM::Light::Fire },
        { ColumnId_OffByDefault, ESM::Light::OffDefault }, { -1, 0 } };

    for (std::int32_t i = 0; sLightFlagTable[i].mName != -1; ++i) {
        mColumns.emplace_back(sLightFlagTable[i].mName, Display_Boolean);
        lightColumns.mFlags.insert(std::make_pair(&mColumns.back(), sLightFlagTable[i].mFlag));
    }

    const RefIdColumn* key = addColumn(ColumnId_IsKey, Display_Boolean);

    NpcColumns npcColumns(actorsColumns);

    npcColumns.mRace = addColumn(ColumnId_Race, Display_Race);

    npcColumns.mClass = addColumn(ColumnId_Class, Display_Class);

    // NAME32 enforced in IdCompletionDelegate::createEditor()
    npcColumns.mFaction = addColumn(ColumnId_Faction, Display_Faction);
    const std::int32_t npcRank = addLinkedColumn(ColumnId_NpcRank, Display_UnsignedInteger8);

    npcColumns.mHair = addColumn(Columns::Columnid_Hair, Display_BodyPart);

    npcColumns.mHead = addColumn(ColumnId_Head, Display_BodyPart);

    npcColumns.mGender = addColumn(ColumnId_Gender, Display_GenderNpc);

    npcColumns.mFlags.insert(std::make_pair(essential, ESM::NPC::Essential));

    npcColumns.mFlags.insert(std::make_pair(respawn, ESM::NPC::Respawn));

    npcColumns.mFlags.insert(std::make_pair(autoCalc, ESM::NPC::Autocalc));

    // Re-used from Creature records.
    npcColumns.mBloodType = bloodType;

    // Need a way to add a table of stats and values (rather than adding a long list of
    // entries in the dialogue subview) E.g. attributes+stats(health, mana, fatigue), skills
    // These needs to be driven from the autocalculated setting.

    // Nested table
    npcColumns.mAttributes = addColumn(ColumnId_NpcAttributes, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> attrMap;
    attrMap.insert(std::make_pair(UniversalId::Type_Npc, new NpcAttributesRefIdAdapter()));
    mNestedAdapters.emplace_back(&mColumns.back(), attrMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Attribute, Display_Attribute, false, false);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_UChar, Display_UnsignedInteger8);

    // Nested table
    npcColumns.mSkills = addColumn(ColumnId_NpcSkills, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> skillsMap;
    skillsMap.insert(std::make_pair(UniversalId::Type_Npc, new NpcSkillsRefIdAdapter()));
    mNestedAdapters.emplace_back(&mColumns.back(), skillsMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Skill, Display_SkillId, false, false);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_UChar, Display_UnsignedInteger8);

    // Nested list
    const std::int32_t npcMisc = getColumns();
    npcColumns.mMisc = addColumn(ColumnId_NpcMisc, Display_NestedHeader, Flag_Dialogue | Flag_Dialogue_List);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> miscMap;
    miscMap.insert(std::make_pair(UniversalId::Type_Npc, new NpcMiscRefIdAdapter()));
    mNestedAdapters.emplace_back(&mColumns.back(), miscMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Level, Display_SignedInteger16);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Health, Display_UnsignedInteger16);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Mana, Display_UnsignedInteger16);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Fatigue, Display_UnsignedInteger16);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_NpcDisposition, Display_UnsignedInteger8);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_NpcReputation, Display_UnsignedInteger8);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_NpcRank, Display_UnsignedInteger8);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_Gold, Display_Integer);

    WeaponColumns weaponColumns(enchantableColumns);

    weaponColumns.mType = addColumn(ColumnId_WeaponType, Display_WeaponType);

    weaponColumns.mHealth = health;

    weaponColumns.mSpeed = addColumn(ColumnId_WeaponSpeed, Display_Float);

    weaponColumns.mReach = addColumn(ColumnId_WeaponReach, Display_Float);

    for (std::int32_t i = 0; i < 3; ++i) {
        const RefIdColumn** column
            = i == 0 ? weaponColumns.mChop : (i == 1 ? weaponColumns.mSlash : weaponColumns.mThrust);

        for (std::int32_t j = 0; j < 2; ++j) {
            column[j] = addColumn(ColumnId_MinChop + i * 2 + j, Display_Integer);
        }
    }

    static const struct
    {
        std::int32_t mName;
        std::uint32_t mFlag;
    } sWeaponFlagTable[]
        = { { ColumnId_Magical, ESM::Weapon::Magical }, { ColumnId_Silver, ESM::Weapon::Silver }, { -1, 0 } };

    for (std::int32_t i = 0; sWeaponFlagTable[i].mName != -1; ++i) {
        mColumns.emplace_back(sWeaponFlagTable[i].mName, Display_Boolean);
        weaponColumns.mFlags.insert(std::make_pair(&mColumns.back(), sWeaponFlagTable[i].mFlag));
    }

    // Nested table
    const RefIdColumn* partRef = addColumn(ColumnId_PartRefList, Display_NestedHeader, Flag_Dialogue);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> partMap;
    partMap.insert(
        std::make_pair(UniversalId::Type_Armor, new BodyPartRefIdAdapter<ESM::Armor>(UniversalId::Type_Armor))
    );
    partMap.insert(
        std::make_pair(UniversalId::Type_Clothing, new BodyPartRefIdAdapter<ESM::Clothing>(UniversalId::Type_Clothing))
    );
    mNestedAdapters.emplace_back(&mColumns.back(), partMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PartRefType, Display_PartRefType);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PartRefMale, Display_BodyPart);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_PartRefFemale, Display_BodyPart);

    LevListColumns creatureLevListColumns(baseColumns);
    LevListColumns itemLevListColumns(baseColumns);
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> creatureLevListMap, itemLevListMap;
    creatureLevListMap.insert(
        std::make_pair(
            UniversalId::Type_CreatureLevelledList,
            new NestedLevListRefIdAdapter<ESM::CreatureLevList>(UniversalId::Type_CreatureLevelledList)
        )
    );
    itemLevListMap.insert(
        std::make_pair(
            UniversalId::Type_ItemLevelledList,
            new NestedLevListRefIdAdapter<ESM::ItemLevList>(UniversalId::Type_ItemLevelledList)
        )
    );

    // Levelled creature nested table
    creatureLevListColumns.mLevList = addColumn(ColumnId_LevelledList, Display_NestedHeader, Flag_Dialogue);
    mNestedAdapters.emplace_back(&mColumns.back(), creatureLevListMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_LevelledCreatureId, Display_Referenceable);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_LevelledItemLevel, Display_Integer);

    // Levelled item nested table
    itemLevListColumns.mLevList = addColumn(ColumnId_LevelledList, Display_NestedHeader, Flag_Dialogue);
    mNestedAdapters.emplace_back(&mColumns.back(), itemLevListMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_LevelledItemId, Display_Referenceable);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_LevelledItemLevel, Display_Integer);

    // Shared levelled list nested list
    const std::int32_t levelledListSettings = getColumns();
    creatureLevListColumns.mNestedListLevList
        = addColumn(ColumnId_LevelledList, Display_NestedHeader, Flag_Dialogue | Flag_Dialogue_List);
    itemLevListColumns.mNestedListLevList = &mColumns.back();
    std::map<UniversalId::Type, NestedRefIdAdapterBase*> nestedListLevListMap;
    nestedListLevListMap.insert(
        std::make_pair(
            UniversalId::Type_CreatureLevelledList,
            new NestedListLevListRefIdAdapter<ESM::CreatureLevList>(UniversalId::Type_CreatureLevelledList)
        )
    );
    nestedListLevListMap.insert(
        std::make_pair(
            UniversalId::Type_ItemLevelledList,
            new NestedListLevListRefIdAdapter<ESM::ItemLevList>(UniversalId::Type_ItemLevelledList)
        )
    );
    mNestedAdapters.emplace_back(&mColumns.back(), nestedListLevListMap);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_LevelledItemTypeEach, Display_Boolean);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_LevelledItemType, Display_Boolean);
    mColumns.back().addColumn<RefIdColumn>(ColumnId_LevelledItemChanceNone, Display_UnsignedInteger8);

    linkColumn(npcRank, UniversalId::Type_Npc, npcMisc, 0, ColumnId_NpcRank);

    const std::int32_t effect1 = addLinkedColumn(ColumnId_IngredientEffect1, Display_IngredEffectId);
    linkColumn(effect1, UniversalId::Type_Ingredient, ingredientEffects, 0, ColumnId_EffectId);

    const std::int32_t effect2 = addLinkedColumn(ColumnId_IngredientEffect2, Display_IngredEffectId);
    linkColumn(effect2, UniversalId::Type_Ingredient, ingredientEffects, 1, ColumnId_EffectId);

    const std::int32_t effect3 = addLinkedColumn(ColumnId_IngredientEffect3, Display_IngredEffectId);
    linkColumn(effect3, UniversalId::Type_Ingredient, ingredientEffects, 2, ColumnId_EffectId);

    const std::int32_t effect4 = addLinkedColumn(ColumnId_IngredientEffect4, Display_IngredEffectId);
    linkColumn(effect4, UniversalId::Type_Ingredient, ingredientEffects, 3, ColumnId_EffectId);

    const std::int32_t level = addLinkedColumn(ColumnId_Level, Display_Integer);
    linkColumn(level, UniversalId::Type_Creature, creatureMisc, 0, ColumnId_Level);
    linkColumn(level, UniversalId::Type_Npc, npcMisc, 0, ColumnId_Level);

    const std::int32_t soul = addLinkedColumn(ColumnId_SoulPoints, Display_Integer);
    linkColumn(soul, UniversalId::Type_Creature, creatureMisc, 0, ColumnId_SoulPoints);

    const std::int32_t calculateAllLevels = addLinkedColumn(ColumnId_LevelledItemType, Display_Boolean);
    linkColumn(
        calculateAllLevels, UniversalId::Type_CreatureLevelledList, levelledListSettings, 0, ColumnId_LevelledItemType
    );

    linkColumn(
        calculateAllLevels, UniversalId::Type_ItemLevelledList, levelledListSettings, 0, ColumnId_LevelledItemType
    );

    // Each adapter also marks the columns it uses with its record type
    std::map<const RefIdColumn*, std::vector<UniversalId::Type>> columnTypes;
    const auto addAdapter = [&](UniversalId::Type type, RefIdAdapter* adapter, const auto& columns,
                                std::initializer_list<const RefIdColumn*> extraColumns = {}) {
        mAdapters.emplace(type, adapter);

        std::vector<const RefIdColumn*> used(extraColumns);
        columns.getColumns(used);
        for (const RefIdColumn* column : used) {
            if (column == nullptr) {
                continue;
            }

            std::vector<UniversalId::Type>& types = columnTypes[column];
            if (types.empty() || types.back() != type) {
                types.push_back(type);
            }
        }
    };

    addAdapter(
        UniversalId::Type_Activator, new NameRefIdAdapter<ESM::Activator>(UniversalId::Type_Activator, nameColumns),
        nameColumns
    );
    addAdapter(UniversalId::Type_Potion, new PotionRefIdAdapter(potionColumns, autoCalc), potionColumns, { autoCalc });
    addAdapter(
        UniversalId::Type_Apparatus, new ApparatusRefIdAdapter(inventoryColumns, apparatusType, toolsColumns.mQuality),
        inventoryColumns, { apparatusType, toolsColumns.mQuality }
    );
    addAdapter(
        UniversalId::Type_Armor, new ArmorRefIdAdapter(enchantableColumns, armorType, health, armor, partRef),
        enchantableColumns, { armorType, health, armor, partRef }
    );
    addAdapter(
        UniversalId::Type_Book, new BookRefIdAdapter(enchantableColumns, bookType, skill, text), enchantableColumns,
        { bookType, skill, text }
    );
    addAdapter(
        UniversalId::Type_Clothing, new ClothingRefIdAdapter(enchantableColumns, clothingType, partRef),
        enchantableColumns, { clothingType, partRef }
    );
    addAdapter(
        UniversalId::Type_Container, new ContainerRefIdAdapter(nameColumns, weightCapacity, organic, respawn, content),
        nameColumns, { weightCapacity, organic, respawn, content }
    );
    addAdapter(UniversalId::Type_Creature, new CreatureRefIdAdapter(creatureColumns), creatureColumns);
    addAdapter(
        UniversalId::Type_Door, new DoorRefIdAdapter(nameColumns, openSound, closeSound), nameColumns,
        { openSound, closeSound }
    );
    addAdapter(UniversalId::Type_Ingredient, new IngredientRefIdAdapter(ingredientColumns), ingredientColumns);
    addAdapter(
        UniversalId::Type_CreatureLevelledList,
        new LevelledListRefIdAdapter<ESM::CreatureLevList>(
            UniversalId::Type_CreatureLevelledList, creatureLevListColumns
        ),
        creatureLevListColumns
    );
    addAdapter(
        UniversalId::Type_ItemLevelledList,
        new LevelledListRefIdAdapter<ESM::ItemLevList>(UniversalId::Type_ItemLevelledList, itemLevListColumns),
        itemLevListColumns
    );
    addAdapter(UniversalId::Type_Light, new LightRefIdAdapter(lightColumns), lightColumns);
    addAdapter(
        UniversalId::Type_Lockpick, new ToolRefIdAdapter<ESM::Lockpick>(UniversalId::Type_Lockpick, toolsColumns),
        toolsColumns
    );
    addAdapter(UniversalId::Type_Miscellaneous, new MiscRefIdAdapter(inventoryColumns, key), inventoryColumns, { key });
    addAdapter(UniversalId::Type_Npc, new NpcRefIdAdapter(npcColumns), npcColumns);
    addAdapter(
        UniversalId::Type_Probe, new ToolRefIdAdapter<ESM::Probe>(UniversalId::Type_Probe, toolsColumns), toolsColumns
    );
    addAdapter(
        UniversalId::Type_Repair, new ToolRefIdAdapter<ESM::Repair>(UniversalId::Type_Repair, toolsColumns),
        toolsColumns
    );
    addAdapter(
        UniversalId::Type_Static, new ModelRefIdAdapter<ESM::Static>(UniversalId::Type_Static, modelColumns),
        modelColumns
    );
    addAdapter(UniversalId::Type_Weapon, new WeaponRefIdAdapter(weaponColumns), weaponColumns);

    for (RefIdColumn& column : mColumns) {
        for (UniversalId::Type type : columnTypes[&column]) {
            column.addRecordType(type);
        }
    }
}

std::int32_t CSMWorld::RefIdCollection::addLinkedColumn(Columns::ColumnId id, ColumnBase::Display display) {
    const std::int32_t index = getColumns();
    addColumn(id, display, ColumnBase::Flag_Table);
    return index;
}

void CSMWorld::RefIdCollection::linkColumn(
    std::int32_t column,
    UniversalId::Type type,
    std::int32_t parentColumn,
    std::int32_t row,
    Columns::ColumnId nestedId
) {
    const std::int32_t nestedColumn = findNestedColumnIndex(parentColumn, nestedId);
    const NestedCell cell{ .mParentColumn = parentColumn, .mRow = row, .mColumn = nestedColumn };
    mLinkedColumns[column].push_back({ .mType = type, .mCell = cell });
    mColumns.at(static_cast<std::size_t>(column)).addRecordType(type);
}

CSMWorld::RefIdCollection::~RefIdCollection() {
    for (auto& adapter : mAdapters) {
        delete adapter.second;
    }

    for (auto& nestedAdapter : mNestedAdapters) {
        for (const auto& adapter : nestedAdapter.second) {
            delete adapter.second;
        }
    }
}

std::int32_t CSMWorld::RefIdCollection::getSize() const {
    return mData.getSize();
}

ESM::RefId CSMWorld::RefIdCollection::getId(std::int32_t index) const {
    return getRefId(getData(index, 0));
}

std::int32_t CSMWorld::RefIdCollection::getIndex(const ESM::RefId& id) const {
    std::int32_t index = searchId(id);

    if (index == -1) {
        throw std::runtime_error("ID is not found in RefId collection: " + id.toDebugString());
    }

    return index;
}

std::int32_t CSMWorld::RefIdCollection::getColumns() const {
    return static_cast<std::int32_t>(mColumns.size());
}

const CSMWorld::ColumnBase& CSMWorld::RefIdCollection::getColumn(std::int32_t column) const {
    return mColumns.at(static_cast<std::size_t>(column));
}

const CSMWorld::ColumnBase* CSMWorld::RefIdCollection::getCellColumn(std::int32_t row, std::int32_t column) const {
    const auto it = mLinkedColumns.find(column);
    if (it == mLinkedColumns.end()) {
        return &getColumn(column);
    }

    const auto cell = findLinkedCell(row, it->second);
    return cell ? &mColumns.at(static_cast<std::size_t>(cell->mParentColumn)).nestedColumn(cell->mColumn) : nullptr;
}

std::optional<CSMWorld::NestedCollection::NestedCell> CSMWorld::RefIdCollection::findLinkedCell(
    std::int32_t row,
    const std::vector<LinkedSource>& sources
) const {
    const auto [localRow, type] = mData.globalToLocalIndex(row);
    for (const auto& source : sources) {
        if (source.mType != type) {
            continue;
        }

        const NestedCell& cell = source.mCell;
        const RefIdColumn& parent = mColumns.at(static_cast<std::size_t>(cell.mParentColumn));
        if (cell.mRow < getNestedAdapter(parent, type).getNestedRowsCount(&parent, mData, localRow)) {
            return cell;
        }
    }
    return std::nullopt;
}

std::optional<CSMWorld::NestedCollection::NestedCell> CSMWorld::RefIdCollection::getLinkedCell(
    std::int32_t row,
    std::int32_t column
) const {
    const auto it = mLinkedColumns.find(column);
    return it == mLinkedColumns.end() ? std::nullopt : findLinkedCell(row, it->second);
}

std::int32_t CSMWorld::RefIdCollection::findLinkedColumn(std::int32_t row, const NestedCell& cell) const {
    for (const auto& [column, sources] : mLinkedColumns) {
        for (const auto& source : sources) {
            if (source.mCell == cell && source.mType == mData.globalToLocalIndex(row).second) {
                return column;
            }
        }
    }

    return -1;
}

QVariant CSMWorld::RefIdCollection::getData(std::int32_t index, std::int32_t column) const {
    if (const auto it = mLinkedColumns.find(column); it != mLinkedColumns.end()) {
        const auto cell = findLinkedCell(index, it->second);
        return cell ? getNestedData(index, cell->mParentColumn, cell->mRow, cell->mColumn) : QVariant();
    }

    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(index);

    const RefIdAdapter& adaptor = findAdapter(localIndex.second);

    return adaptor.getData(&mColumns.at(static_cast<std::size_t>(column)), mData, localIndex.first);
}

QVariant CSMWorld::RefIdCollection::getNestedData(
    std::int32_t row,
    std::int32_t column,
    std::int32_t subRow,
    std::int32_t subColumn
) const {
    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(row);
    const CSMWorld::NestedRefIdAdapterBase& nestedAdapter
        = getNestedAdapter(mColumns.at(static_cast<std::size_t>(column)), localIndex.second);

    return nestedAdapter.getNestedData(
        &mColumns.at(static_cast<std::size_t>(column)), mData, localIndex.first, subRow, subColumn
    );
}

void CSMWorld::RefIdCollection::setData(std::int32_t index, std::int32_t column, const QVariant& data) {
    if (const auto it = mLinkedColumns.find(column); it != mLinkedColumns.end()) {
        if (const auto cell = findLinkedCell(index, it->second)) {
            setNestedData(index, cell->mParentColumn, data, cell->mRow, cell->mColumn);
        }

        return;
    }

    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(index);

    const RefIdAdapter& adaptor = findAdapter(localIndex.second);

    adaptor.setData(&mColumns.at(static_cast<std::size_t>(column)), mData, localIndex.first, data);
}

void CSMWorld::RefIdCollection::setNestedData(
    std::int32_t row,
    std::int32_t column,
    const QVariant& data,
    std::int32_t subRow,
    std::int32_t subColumn
) {
    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(row);
    const CSMWorld::NestedRefIdAdapterBase& nestedAdapter
        = getNestedAdapter(mColumns.at(static_cast<std::size_t>(column)), localIndex.second);

    nestedAdapter.setNestedData(
        &mColumns.at(static_cast<std::size_t>(column)), mData, localIndex.first, data, subRow, subColumn
    );
}

void CSMWorld::RefIdCollection::removeRows(std::int32_t index, std::int32_t count) {
    mData.erase(index, count);
}

void CSMWorld::RefIdCollection::removeNestedRows(std::int32_t row, std::int32_t column, std::int32_t subRow) {
    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(row);
    const CSMWorld::NestedRefIdAdapterBase& nestedAdapter
        = getNestedAdapter(mColumns.at(static_cast<std::size_t>(column)), localIndex.second);

    nestedAdapter.removeNestedRow(&mColumns.at(static_cast<std::size_t>(column)), mData, localIndex.first, subRow);
}

void CSMWorld::RefIdCollection::appendBlankRecord(const ESM::RefId& id, UniversalId::Type type) {
    mData.appendRecord(type, id, false);
}

std::int32_t CSMWorld::RefIdCollection::searchId(const ESM::RefId& id) const {
    const RefIdData::LocalIndex localIndex = mData.searchId(id);

    if (localIndex.first == -1) {
        return -1;
    }

    return mData.localToGlobalIndex(localIndex);
}

void CSMWorld::RefIdCollection::replace(std::int32_t index, std::unique_ptr<RecordBase> record) {
    mData.getRecord(mData.globalToLocalIndex(index)).assign(*record.release());
}

void CSMWorld::RefIdCollection::cloneRecord(
    const ESM::RefId& origin,
    const ESM::RefId& destination,
    const CSMWorld::UniversalId::Type type
) {
    std::unique_ptr<RecordBase> newRecord = mData.getRecord(mData.searchId(origin)).modifiedCopy();
    auto adapter = mAdapters.find(type);
    assert(adapter != mAdapters.end());
    adapter->second->setId(*newRecord, destination.getRefIdString());
    mData.insertRecord(std::move(newRecord), type, destination);
}

bool CSMWorld::RefIdCollection::touchRecord(const ESM::RefId& id) {
    throw std::runtime_error("RefIdCollection::touchRecord is unimplemented");
}

void CSMWorld::RefIdCollection::appendRecord(std::unique_ptr<RecordBase> record, UniversalId::Type type) {
    auto id = findAdapter(type).getId(*record.get());

    std::int32_t index = mData.getAppendIndex(type);

    mData.appendRecord(type, id, false);

    mData.getRecord(mData.globalToLocalIndex(index)).assign(*record.release());
}

const CSMWorld::RecordBase& CSMWorld::RefIdCollection::getRecord(const ESM::RefId& id) const {
    return mData.getRecord(mData.searchId(id));
}

const CSMWorld::RecordBase& CSMWorld::RefIdCollection::getRecord(std::int32_t index) const {
    return mData.getRecord(mData.globalToLocalIndex(index));
}

void CSMWorld::RefIdCollection::load(ESM::ESMReader& reader, bool base, UniversalId::Type type) {
    mData.load(reader, base, type);
}

std::int32_t CSMWorld::RefIdCollection::getAppendIndex(const ESM::RefId& id, UniversalId::Type type) const {
    return mData.getAppendIndex(type);
}

std::vector<ESM::RefId> CSMWorld::RefIdCollection::getIds(bool listDeleted) const {
    return mData.getIds(listDeleted);
}

bool CSMWorld::RefIdCollection::reorderRows(std::int32_t baseIndex, const std::vector<std::int32_t>& newOrder) {
    return false;
}

void CSMWorld::RefIdCollection::save(std::int32_t index, ESM::ESMWriter& writer) const {
    mData.save(index, writer);
}

const CSMWorld::RefIdData& CSMWorld::RefIdCollection::getDataSet() const {
    return mData;
}

std::int32_t CSMWorld::RefIdCollection::getNestedRowsCount(std::int32_t row, std::int32_t column) const {
    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(row);
    const CSMWorld::NestedRefIdAdapterBase& nestedAdapter
        = getNestedAdapter(mColumns.at(static_cast<std::size_t>(column)), localIndex.second);

    return nestedAdapter.getNestedRowsCount(&mColumns.at(static_cast<std::size_t>(column)), mData, localIndex.first);
}

std::int32_t CSMWorld::RefIdCollection::getNestedColumnsCount(std::int32_t row, std::int32_t column) const {
    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(row);
    const CSMWorld::NestedRefIdAdapterBase& nestedAdapter
        = getNestedAdapter(mColumns.at(static_cast<std::size_t>(column)), localIndex.second);

    return nestedAdapter.getNestedColumnsCount(&mColumns.at(static_cast<std::size_t>(column)), mData);
}

CSMWorld::NestableColumn* CSMWorld::RefIdCollection::getNestableColumn(std::int32_t column) {
    return &mColumns.at(static_cast<std::size_t>(column));
}

void CSMWorld::RefIdCollection::addNestedRow(std::int32_t row, std::int32_t col, std::int32_t position) {
    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(row);
    const CSMWorld::NestedRefIdAdapterBase& nestedAdapter
        = getNestedAdapter(mColumns.at(static_cast<std::size_t>(col)), localIndex.second);

    nestedAdapter.addNestedRow(&mColumns.at(static_cast<std::size_t>(col)), mData, localIndex.first, position);
}

void CSMWorld::RefIdCollection::setNestedTable(
    std::int32_t row,
    std::int32_t column,
    const CSMWorld::NestedTableWrapperBase& nestedTable
) {
    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(row);
    const CSMWorld::NestedRefIdAdapterBase& nestedAdapter
        = getNestedAdapter(mColumns.at(static_cast<std::size_t>(column)), localIndex.second);

    nestedAdapter.setNestedTable(&mColumns.at(static_cast<std::size_t>(column)), mData, localIndex.first, nestedTable);
}

CSMWorld::NestedTableWrapperBase* CSMWorld::RefIdCollection::nestedTable(std::int32_t row, std::int32_t column) const {
    RefIdData::LocalIndex localIndex = mData.globalToLocalIndex(row);
    const CSMWorld::NestedRefIdAdapterBase& nestedAdapter
        = getNestedAdapter(mColumns.at(static_cast<std::size_t>(column)), localIndex.second);

    return nestedAdapter.nestedTable(&mColumns.at(static_cast<std::size_t>(column)), mData, localIndex.first);
}

const CSMWorld::NestedRefIdAdapterBase& CSMWorld::RefIdCollection::getNestedAdapter(
    const CSMWorld::ColumnBase& column,
    UniversalId::Type type
) const {
    for (const auto& nestedAdapter : mNestedAdapters) {
        if ((nestedAdapter.first) == &column) {
            const auto it = (nestedAdapter.second).find(type);

            if (it == (nestedAdapter.second).end()) {
                throw std::runtime_error("No such type in the nestedadapters");
            }

            return *it->second;
        }
    }
    throw std::runtime_error("No such column in the nestedadapters");
}

void CSMWorld::RefIdCollection::copyTo(std::int32_t index, RefIdCollection& target) const {
    mData.copyTo(index, target.mData);
}
