#pragma once

#include <cstdint>

#include <MyGUI_Delegate.h>
#include <MyGUI_TextBox.h>
#include <MyGUI_Widget.h>

#include <apps/openmw/mwmechanics/stat.hpp>
#include <components/esm/attr.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/effectlist.hpp>
#include <components/esm3/loadmgef.hpp>
#include <components/esm3/loadskil.hpp>

namespace MyGUI
{
class ImageBox;
class ControllerItem;
} // namespace MyGUI

namespace MWBase
{
class WindowManager;
}

/*
  This file contains various custom widgets used in OpenMW.
 */

namespace MWGui
{
namespace Widgets
{
class MWEffectList;

struct SpellEffectParams
{
    SpellEffectParams() = default;

    bool mNoTarget = false; // potion effects for example have no target (target
                            // is always the player)
    bool mIsConstant = false; // constant effect means that duration will not be displayed
    bool mNoMagnitude = false; // effect magnitude will not be displayed (e.g ingredients)

    bool mKnown = true; // is this effect known to the player? (If not, will
                        // display as a question mark instead)

    // value of EmptyRefId here means the effect is unknown to the player
    ESM::RefId mEffectID, mSkill, mAttribute;

    // value of -1 here means the value is unavailable
    std::int32_t mMagnMin = -1, mMagnMax = -1, mRange = -1, mDuration = -1;

    // value of 0 -> no area effect
    std::int32_t mArea = 0;
};

using SpellEffectList = std::vector<SpellEffectParams>;

class MWSkill final : public MyGUI::Widget
{
    MYGUI_RTTI_DERIVED(MWSkill)
public:
    MWSkill();

    using SkillValue = MWMechanics::Stat<float>;

    void setSkillId(ESM::RefId skillId);
    void setSkillValue(const SkillValue& value);

    ESM::RefId getSkillId() const { return mSkillId; }

    const SkillValue& getSkillValue() const { return mValue; }

    // Events
    using EventHandle_SkillVoid = MyGUI::delegates::MultiDelegate<MWSkill*>;

    /** Event : Skill clicked.\n
        signature : void method(MWSkill* sender)\n
    */
    EventHandle_SkillVoid eventClicked;

    void setStateSelected(bool selected);

protected:
    ~MWSkill() override;

    void initialiseOverride() override;

    void onClicked(MyGUI::Widget* sender);

private:
    void updateWidgets();

    ESM::RefId mSkillId;
    SkillValue mValue;
    MyGUI::TextBox* mSkillNameWidget = nullptr;
    MyGUI::TextBox* mSkillValueWidget = nullptr;
};

using MWSkillPtr = MWSkill*;

class MWAttribute final : public MyGUI::Widget
{
    MYGUI_RTTI_DERIVED(MWAttribute)
public:
    MWAttribute();

    using AttributeValue = MWMechanics::AttributeValue;

    void setAttributeId(ESM::RefId attributeId);
    void setAttributeValue(const AttributeValue& value);

    ESM::RefId getAttributeId() const { return mId; }

    const AttributeValue& getAttributeValue() const { return mValue; }

    // Events
    using EventHandle_AttributeVoid = MyGUI::delegates::MultiDelegate<MWAttribute*>;

    /** Event : Attribute clicked.\n
        signature : void method(MWAttribute* sender)\n
    */
    EventHandle_AttributeVoid eventClicked;

    void setStateSelected(bool selected);

protected:
    ~MWAttribute() override = default;

    void initialiseOverride() override;

    void onClicked(MyGUI::Widget* sender);

private:
    void updateWidgets();

    ESM::RefId mId;
    AttributeValue mValue;
    MyGUI::TextBox* mAttributeNameWidget = nullptr;
    MyGUI::TextBox* mAttributeValueWidget = nullptr;
};

using MWAttributePtr = MWAttribute*;

/**
 * @todo remove this class and use MWEffectList instead
 */
class MWSpellEffect;

class MWSpell final : public MyGUI::Widget
{
    MYGUI_RTTI_DERIVED(MWSpell)
public:
    MWSpell();

    void setSpellId(const ESM::RefId& id);

    /**
     * @param vector to store the created effect widgets
     * @param parent widget
     * @param coordinates to use, will be expanded if more space is needed
     * @param spell category, if this is 0, this means the spell effects are permanent and won't display e.g.
     * duration
     * @param various flags, see MWEffectList::EffectFlags
     */
    void createEffectWidgets(
        std::vector<MyGUI::Widget*>& effects,
        MyGUI::Widget* creator,
        MyGUI::IntCoord& coord,
        std::int32_t flags
    );

    const ESM::RefId& getSpellId() const { return mId; }

    void setStateSelected(bool selected);

protected:
    ~MWSpell() override;

    void initialiseOverride() override;

private:
    void updateWidgets();

    ESM::RefId mId;
    MyGUI::TextBox* mSpellNameWidget = nullptr;
};

using MWSpellPtr = MWSpell*;

class MWEffectList final : public MyGUI::Widget
{
    MYGUI_RTTI_DERIVED(MWEffectList)
public:
    MWEffectList();

    enum EffectFlags
    {
        EF_NoTarget = 0x01, // potions have no target (target is always the player)
        EF_Constant = 0x02, // constant effect means that duration will not be displayed
        EF_NoMagnitude = 0x04 // ingredients have no magnitude
    };

    void setEffectList(const SpellEffectList& list);

    static SpellEffectList effectListFromESM(const ESM::EffectList* effects);

    /**
     * @param vector to store the created effect widgets
     * @param parent widget
     * @param coordinates to use, will be expanded if more space is needed
     * @param center the effect widgets horizontally
     * @param various flags, see MWEffectList::EffectFlags
     */
    void createEffectWidgets(
        std::vector<MyGUI::Widget*>& effects,
        MyGUI::Widget* creator,
        MyGUI::IntCoord& coord,
        bool center,
        std::int32_t flags
    );

protected:
    ~MWEffectList() override;

    void initialiseOverride() override;

private:
    void updateWidgets();

    SpellEffectList mEffectList;
};

using MWEffectListPtr = MWEffectList*;

class MWSpellEffect final : public MyGUI::Widget
{
    MYGUI_RTTI_DERIVED(MWSpellEffect)
public:
    MWSpellEffect();

    using SpellEffectValue = ESM::ENAMstruct;

    void setSpellEffect(const SpellEffectParams& params);

    std::int32_t getRequestedWidth() const { return mRequestedWidth; }

    void setStateSelected(bool selected);

protected:
    ~MWSpellEffect() override;

    void initialiseOverride() override;

private:
    static constexpr std::int32_t sIconOffset = 24;

    void updateWidgets();

    SpellEffectParams mEffectParams;
    MyGUI::ImageBox* mImageWidget = nullptr;
    MyGUI::TextBox* mTextWidget = nullptr;
    std::int32_t mRequestedWidth = 0;
};

using MWSpellEffectPtr = MWSpellEffect*;

class MWDynamicStat final : public MyGUI::Widget
{
    MYGUI_RTTI_DERIVED(MWDynamicStat)
public:
    MWDynamicStat();

    void setValue(std::int32_t cur, std::int32_t max);
    void setTitle(std::string_view text);

    std::int32_t getValue() const { return mValue; }

    std::int32_t getMax() const { return mMax; }

protected:
    ~MWDynamicStat() override;

    void initialiseOverride() override;

private:
    std::int32_t mValue = 0, mMax = 1;
    MyGUI::TextBox* mTextWidget = nullptr;
    MyGUI::ProgressBar* mBarWidget = nullptr;
    MyGUI::TextBox* mBarTextWidget = nullptr;
};

using MWDynamicStatPtr = MWDynamicStat*;
} // namespace Widgets
} // namespace MWGui
