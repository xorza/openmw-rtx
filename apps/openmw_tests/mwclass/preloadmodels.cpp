#include <cstdint>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <apps/openmw/mwclass/preloadmodels.hpp>
#include <apps/openmw/mwrender/actorutil.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/modelstopreload.hpp>
#include <components/esm3/loadarmo.hpp>
#include <components/esm3/loadbody.hpp>
#include <components/esm3/loadclot.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loadlevlist.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadweap.hpp>
#include <components/settings/values.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWClass {
namespace {
std::vector<std::string> namesOf(const std::vector<VFS::Path::NormalizedView>& models) {
    std::vector<std::string> names;
    names.reserve(models.size());
    for (const VFS::Path::NormalizedView model : models) {
        names.emplace_back(model.value());
    }
    return names;
}

/// **An NPC the game never met is preloaded in what its record carries**: a shirt with a male and a
/// female part, and a cuirass with a male part alone, list the female shirt and the male cuirass for
/// a woman, the male of each for a man. A spear and a torch list their own, a potion nothing, and a levelled item what
/// may be drawn for the player's level, the list that names itself once.
TEST(MWClassPreloadModelsTest, anUnmetNpcListsWhatItsRecordMayWearAndHold) {
    MWWorld::ESMStore store;
    const auto part = [&](std::string_view id, std::string_view model) {
        ESM::BodyPart record;
        record.blank();
        record.mId = ESM::RefId::stringRefId(id);
        record.mModel = std::string(model);
        store.insertStatic(record);
    };
    part("shirt_m", "meshes/c/shirt_m.nif");
    part("shirt_f", "meshes/c/shirt_f.nif");
    part("cuirass_m", "meshes/a/cuirass_m.nif");

    ESM::Clothing shirt;
    shirt.blank();
    shirt.mId = ESM::RefId::stringRefId("shirt");
    shirt.mParts.mParts.push_back(
        ESM::PartReference{
            .mPart = 8, .mMale = ESM::RefId::stringRefId("shirt_m"), .mFemale = ESM::RefId::stringRefId("shirt_f") }
    );
    store.insertStatic(shirt);
    ESM::Armor cuirass;
    cuirass.blank();
    cuirass.mId = ESM::RefId::stringRefId("cuirass");
    cuirass.mParts.mParts.push_back(
        ESM::PartReference{ .mPart = 1, .mMale = ESM::RefId::stringRefId("cuirass_m"), .mFemale = {} }
    );
    store.insertStatic(cuirass);

    const auto held = [&](auto record, std::string_view id, std::string_view model) {
        record.blank();
        record.mId = ESM::RefId::stringRefId(id);
        record.mModel = std::string(model);
        store.insertStatic(record);
    };
    held(ESM::Weapon(), "spear", "meshes/w/spear.nif");
    held(ESM::Weapon(), "iron", "meshes/w/iron.nif");
    held(ESM::Weapon(), "steel", "meshes/w/steel.nif");
    held(ESM::Weapon(), "glass", "meshes/w/glass.nif");
    held(ESM::Light(), "torch", "meshes/l/torch.nif");
    ESM::ItemLevList drawn;
    drawn.blank();
    drawn.mId = ESM::RefId::stringRefId("l_random");
    drawn.mList = { { .mId = ESM::RefId::stringRefId("iron"), .mLevel = 1 },
        { .mId = ESM::RefId::stringRefId("steel"), .mLevel = 5 },
        { .mId = ESM::RefId::stringRefId("l_random"), .mLevel = 5 },
        { .mId = ESM::RefId::stringRefId("glass"), .mLevel = 9 } };
    store.insertStatic(drawn);

    ESM::NPC npc;
    npc.blank();
    npc.mInventory.mList = { ESM::ContItem{ .mCount = 1, .mItem = ESM::RefId::stringRefId("shirt") },
        ESM::ContItem{ .mCount = 1, .mItem = ESM::RefId::stringRefId("cuirass") },
        ESM::ContItem{ .mCount = 1, .mItem = ESM::RefId::stringRefId("l_random") },
        ESM::ContItem{ .mCount = 1, .mItem = ESM::RefId::stringRefId("potion") },
        ESM::ContItem{ .mCount = 1, .mItem = ESM::RefId::stringRefId("torch") },
        ESM::ContItem{ .mCount = 1, .mItem = ESM::RefId::stringRefId("spear") } };

    const auto listed = [&](const bool female, const std::int32_t level) {
        MWWorld::ModelsToPreload models;
        appendCarriedModels(store, npc.mInventory, female, level, models);
        return namesOf(models.mModels);
    };
    EXPECT_EQ(
        listed(true, 1),
        (std::vector<std::string>{ "meshes/c/shirt_f.nif", "meshes/a/cuirass_m.nif", "meshes/l/torch.nif",
            "meshes/w/spear.nif", "meshes/w/iron.nif" })
    );
    EXPECT_EQ(
        listed(false, 6),
        (std::vector<std::string>{ "meshes/c/shirt_m.nif", "meshes/a/cuirass_m.nif", "meshes/l/torch.nif",
            "meshes/w/spear.nif", "meshes/w/steel.nif" })
    ) << "the highest level up to the player's alone";

    drawn.mFlags = ESM::ItemLevList::AllLevels;
    drawn.mId = ESM::RefId::stringRefId("l_random_all");
    store.insertStatic(drawn);
    npc.mInventory.mList[2].mItem = drawn.mId;
    EXPECT_EQ(
        listed(false, 6),
        (std::vector<std::string>{ "meshes/c/shirt_m.nif", "meshes/a/cuirass_m.nif", "meshes/l/torch.nif",
            "meshes/w/spear.nif", "meshes/w/iron.nif", "meshes/w/steel.nif", "meshes/w/steel.nif" })
    ) << "the whole list up to the level, and then the one it names";

    // A creature holds what its record names where it carries weapons, and else nothing.
    ESM::Creature creature;
    creature.blank();
    creature.mModel = std::string("meshes/r/goblin.nif");
    creature.mInventory.mList = { ESM::ContItem{ .mCount = 1, .mItem = ESM::RefId::stringRefId("spear") } };
    const auto listedOf = [&](const std::uint8_t flags) {
        creature.mFlags = flags;
        MWWorld::ModelsToPreload models;
        appendCreatureModels(store, creature, 1, models);
        return namesOf(models.mModels);
    };
    EXPECT_EQ(
        listedOf(ESM::Creature::Weapon), (std::vector<std::string>{ "meshes/r/goblin.nif", "meshes/w/spear.nif" })
    );
    EXPECT_EQ(listedOf(0), (std::vector<std::string>{ "meshes/r/goblin.nif" }));
}

/// **A weapon and a shield are also listed as sheathed, each under its own setting**, and what stands beside each is
/// named after it.
TEST(MWClassPreloadModelsTest, aWeaponAndAShieldAreListedAsSheathedUnderTheSettings) {
    MWWorld::ESMStore store;
    ESM::Weapon spear;
    spear.blank();
    spear.mId = ESM::RefId::stringRefId("spear");
    spear.mModel = std::string("meshes/w/spear.nif");
    store.insertStatic(spear);
    ESM::Armor shield;
    shield.blank();
    shield.mId = ESM::RefId::stringRefId("shield");
    for (const auto& [id, model, part] : { std::tuple("plate", "meshes/a/plate.nif", ESM::PRT_Shield),
             { "strap", "meshes/a/strap.nif", ESM::PRT_LForearm } }) {
        ESM::BodyPart worn;
        worn.blank();
        worn.mId = ESM::RefId::stringRefId(id);
        worn.mModel = std::string(model);
        store.insertStatic(worn);
        shield.mParts.mParts.push_back(
            { .mPart = static_cast<std::uint8_t>(part), .mMale = worn.mId, .mFemale = ESM::RefId() }
        );
    }
    store.insertStatic(shield);

    const auto sheathed = [&](const bool weapons, const bool shields) {
        Settings::game().mWeaponSheathing.set(weapons);
        Settings::game().mShieldSheathing.set(shields);
        MWWorld::ModelsToPreload models;
        EXPECT_TRUE(appendItemModels(store, spear.mId, false, models));
        EXPECT_TRUE(appendItemModels(store, shield.mId, false, models));
        EXPECT_FALSE(appendItemModels(store, ESM::RefId::stringRefId("potion"), false, models));
        EXPECT_EQ(
            namesOf(models.mModels),
            (std::vector<std::string>{ "meshes/w/spear.nif", "meshes/a/plate.nif", "meshes/a/strap.nif" })
        );
        return namesOf(models.mSheathed);
    };
    const bool weaponsWere = Settings::game().mWeaponSheathing;
    const bool shieldsWere = Settings::game().mShieldSheathing;
    EXPECT_EQ(sheathed(true, false), (std::vector<std::string>{ "meshes/w/spear.nif" }));
    EXPECT_EQ(sheathed(false, true), (std::vector<std::string>{ "meshes/a/plate.nif" }));
    EXPECT_TRUE(sheathed(false, false).empty());
    Settings::game().mWeaponSheathing.set(weaponsWere);
    Settings::game().mShieldSheathing.set(shieldsWere);

    EXPECT_EQ(
        MWRender::getSheathedModel(VFS::Path::NormalizedView("meshes/w/spear.nif")).value(), "meshes/w/spear_sh.nif"
    );
    EXPECT_EQ(MWRender::getSheathedModel(VFS::Path::NormalizedView("spear")).value(), "spear_sh");
}

/// **A levelled list is preloaded in every creature it may spawn, each list walked once**: the
/// top list names a rat, a nested list twice and itself, and the nested list a mudcrab, the top
/// list again, a creature of no model and an id nothing holds. The rat and the mudcrab, once
/// each: a walk of each naming, as deep as the content goes, listed the mudcrab twice at the
/// first step and on through every loop.
TEST(MWClassPreloadModelsTest, aLevelledListListsEachCreatureItMaySpawnWalkingEachListOnce) {
    MWWorld::ESMStore store;
    const auto creature = [&](std::string_view id, std::string_view model) {
        ESM::Creature record;
        record.blank();
        record.mId = ESM::RefId::stringRefId(id);
        record.mModel = std::string(model);
        store.insertStatic(record);
    };
    creature("rat", "meshes/r/rat.nif");
    creature("mudcrab", "meshes/r/mudcrab.nif");
    creature("ghost", "");

    const auto item = [](std::string_view id) {
        return ESM::LevelledListBase::LevelItem{ .mId = ESM::RefId::stringRefId(id), .mLevel = 1 };
    };
    const auto list = [&](std::string_view id, std::vector<ESM::LevelledListBase::LevelItem> items) {
        ESM::CreatureLevList record;
        record.blank();
        record.mId = ESM::RefId::stringRefId(id);
        record.mList = std::move(items);
        store.insertStatic(record);
    };
    list("l_top", { item("rat"), item("l_mid"), item("l_top"), item("l_mid") });
    list("l_mid", { item("mudcrab"), item("l_top"), item("ghost"), item("nothing") });

    const ESM::CreatureLevList* const top = store.get<ESM::CreatureLevList>().search(ESM::RefId::stringRefId("l_top"));
    ASSERT_NE(top, nullptr);
    MWWorld::ModelsToPreload models;
    appendLevelledCreatureModels(store, *top, 1, models);
    EXPECT_EQ(namesOf(models.mModels), (std::vector<std::string>{ "meshes/r/rat.nif", "meshes/r/mudcrab.nif" }));
}
} // namespace
} // namespace MWClass
