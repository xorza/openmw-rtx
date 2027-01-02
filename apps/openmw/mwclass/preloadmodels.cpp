#include "preloadmodels.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

#include <apps/openmw/mwmechanics/levelledlist.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/modelstopreload.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadarmo.hpp>
#include <components/esm3/loadbody.hpp>
#include <components/esm3/loadclot.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loadlevlist.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadweap.hpp>
#include <components/settings/values.hpp>

namespace MWClass {
namespace {
/// The models of `parts` as a body of `female` or not wears them: the part for its sex, and the other where the
/// reference names none for it.
void appendPartModels(
    const MWWorld::ESMStore& store,
    const std::vector<ESM::PartReference>& parts,
    const bool female,
    MWWorld::ModelsToPreload& models
) {
    for (const ESM::PartReference& partRef : parts) {
        const ESM::RefId& partname = (female && !partRef.mFemale.empty()) || (!female && partRef.mMale.empty())
            ? partRef.mFemale
            : partRef.mMale;

        const ESM::BodyPart* part = store.get<ESM::BodyPart>().search(partname);
        if (part && !part->mModel.empty()) {
            models.mModels.push_back(part->mModel.getNormalized());
            if (partRef.mPart == ESM::PRT_Shield && Settings::game().mShieldSheathing) {
                models.mSheathed.push_back(part->mModel.getNormalized());
            }
        }
    }
}
} // namespace

bool appendItemModels(
    const MWWorld::ESMStore& store,
    const ESM::RefId& item,
    const bool female,
    MWWorld::ModelsToPreload& models
) {
    if (const ESM::Clothing* clothing = store.get<ESM::Clothing>().search(item)) {
        appendPartModels(store, clothing->mParts.mParts, female, models);
        return true;
    }
    if (const ESM::Armor* armor = store.get<ESM::Armor>().search(item)) {
        appendPartModels(store, armor->mParts.mParts, female, models);
        return true;
    }
    if (const ESM::Weapon* weapon = store.get<ESM::Weapon>().search(item)) {
        if (!weapon->mModel.empty()) {
            models.mModels.push_back(weapon->mModel.getNormalized());
            if (Settings::game().mWeaponSheathing) {
                models.mSheathed.push_back(weapon->mModel.getNormalized());
            }
        }
        return true;
    }
    if (const ESM::Light* light = store.get<ESM::Light>().search(item)) {
        if (!light->mModel.empty()) {
            models.mModels.push_back(light->mModel.getNormalized());
        }
        return true;
    }
    return false;
}

void appendCarriedModels(
    const MWWorld::ESMStore& store,
    const ESM::InventoryList& inventory,
    const bool female,
    const std::int32_t playerLevel,
    MWWorld::ModelsToPreload& models
) {
    std::vector<ESM::RefId> items;
    items.reserve(inventory.mList.size());
    for (const ESM::ContItem& item : inventory.mList) {
        items.push_back(item.mItem);
    }

    // A loop and not a recursion, since a chain of lists is as deep as content makes it, and bounded by the lists the
    // content holds, as each is walked once.
    std::vector<const ESM::ItemLevList*> walked;
    for (std::size_t at = 0; at < items.size(); ++at) {
        const ESM::RefId item = items[at];
        if (appendItemModels(store, item, female, models)) {
            continue;
        }
        if (const ESM::ItemLevList* list = store.get<ESM::ItemLevList>().search(item);
            list != nullptr && std::ranges::find(walked, list) == walked.end()) {
            walked.push_back(list);
            MWMechanics::appendCandidates(*list, false, playerLevel, items);
        }
    }
}

void appendCreatureModels(
    const MWWorld::ESMStore& store,
    const ESM::Creature& creature,
    const std::int32_t playerLevel,
    MWWorld::ModelsToPreload& models
) {
    if (!creature.mModel.empty()) {
        models.mModels.push_back(creature.mModel.getNormalized());
    }
    if ((creature.mFlags & ESM::Creature::Weapon) != 0) {
        appendCarriedModels(store, creature.mInventory, false, playerLevel, models);
    }
}

void appendLevelledCreatureModels(
    const MWWorld::ESMStore& store,
    const ESM::CreatureLevList& list,
    const std::int32_t playerLevel,
    MWWorld::ModelsToPreload& models
) {
    std::vector<const ESM::CreatureLevList*> lists{ &list };
    std::vector<ESM::RefId> candidates;
    for (std::size_t at = 0; at < lists.size(); ++at) {
        candidates.clear();
        MWMechanics::appendCandidates(*lists[at], true, playerLevel, candidates);
        for (const ESM::RefId& candidate : candidates) {
            if (const ESM::Creature* creature = store.get<ESM::Creature>().search(candidate)) {
                appendCreatureModels(store, *creature, playerLevel, models);
            } else if (const ESM::CreatureLevList* nested = store.get<ESM::CreatureLevList>().search(candidate);
                nested != nullptr && std::ranges::find(lists, nested) == lists.end()) {
                lists.push_back(nested);
            }
        }
    }
}
} // namespace MWClass
