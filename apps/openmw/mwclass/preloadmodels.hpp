#pragma once

#include <cstdint>

namespace ESM {
struct Creature;
struct CreatureLevList;
struct InventoryList;
class RefId;
} // namespace ESM

namespace MWWorld {
class ESMStore;
struct ModelsToPreload;
} // namespace MWWorld

/// The models a cell's preloader is asked for out of a reference's record, for what the game builds
/// once it meets the reference and its record alone names.
namespace MWClass {
/// The models of `item`, worn or held by a body of `female` or not, or false where it is none of what an actor shows.
bool appendItemModels(
    const MWWorld::ESMStore& store,
    const ESM::RefId& item,
    bool female,
    MWWorld::ModelsToPreload& models
);

/// The models of what `inventory` names and an actor may wear or hold: an actor the game never met has no inventory of
/// its own yet to name what it equips. A levelled item is drawn once the actor is met, so it lists every item that may
/// be drawn for a player of `playerLevel`, through the lists it names, each walked once.
void appendCarriedModels(
    const MWWorld::ESMStore& store,
    const ESM::InventoryList& inventory,
    bool female,
    std::int32_t playerLevel,
    MWWorld::ModelsToPreload& models
);

/// The models of every creature `list` may spawn for a player of `playerLevel`, and of what each carries, through the
/// lists it names, each walked once: a list named twice or naming itself, which content may do, adds nothing more.
void appendLevelledCreatureModels(
    const MWWorld::ESMStore& store,
    const ESM::CreatureLevList& list,
    std::int32_t playerLevel,
    MWWorld::ModelsToPreload& models
);

/// The models `creature`'s record alone names: its own and what it may hold, where it carries weapons.
void appendCreatureModels(
    const MWWorld::ESMStore& store,
    const ESM::Creature& creature,
    std::int32_t playerLevel,
    MWWorld::ModelsToPreload& models
);
} // namespace MWClass
