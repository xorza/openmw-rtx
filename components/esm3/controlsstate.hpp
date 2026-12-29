#pragma once

namespace ESM
{
class ESMReader;
class ESMWriter;

// format 0, saved games only

struct ControlsState
{
    ControlsState();

    enum Flags
    {
        ViewSwitchDisabled = 0x1,
        ControlsDisabled = 0x4,
        JumpingDisabled = 0x1000,
        LookingDisabled = 0x2000,
        VanityModeDisabled = 0x4000,
        WeaponDrawingDisabled = 0x8000,
        SpellDrawingDisabled = 0x10000
    };

    bool mViewSwitchDisabled = false;
    bool mControlsDisabled = false;
    bool mJumpingDisabled = false;
    bool mLookingDisabled = false;
    bool mVanityModeDisabled = false;
    bool mWeaponDrawingDisabled = false;
    bool mSpellDrawingDisabled = false;

    void load(ESMReader& esm);
    void save(ESMWriter& esm) const;
};
} // namespace ESM
