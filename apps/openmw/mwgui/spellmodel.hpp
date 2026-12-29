#pragma once

#include <cstddef>
#include <cstdint>

#include <apps/openmw/mwworld/ptr.hpp>
#include <components/esm3/effectlist.hpp>

namespace MWGui
{

struct Spell
{
    enum Type
    {
        Type_Power,
        Type_Spell,
        Type_EnchantedItem
    };

    Type mType = Type_Spell;
    std::string mName;
    std::string mCostColumn; // Cost/chance or Cost/charge
    ESM::RefId mId; // Item ID or spell ID
    MWWorld::Ptr mItem; // Only for Type_EnchantedItem
    std::int32_t mCount = 0; // Only for Type_EnchantedItem
    bool mSelected = false; // Is this the currently selected spell/item (only
                            // one can be selected at a time)
    bool mActive = false; // (Items only) is the item equipped?

    Spell() = default;
};

///@brief Model that lists all usable powers, spells and enchanted items for an actor.
class SpellModel
{
public:
    SpellModel(const MWWorld::Ptr& actor, std::string filter);
    explicit SpellModel(const MWWorld::Ptr& actor);

    using ModelIndex = std::int32_t;

    void update();

    Spell getItem(ModelIndex index) const;
    ///< throws for invalid index

    std::size_t getItemCount() const;
    ModelIndex getSelectedIndex() const;
    ///< returns -1 if nothing is selected

private:
    MWWorld::Ptr mActor;

    std::vector<Spell> mSpells;

    std::string mFilter;

    bool matchingEffectExists(const std::string& filter, const ESM::EffectList& effects);
};

} // namespace MWGui
