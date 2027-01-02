#include <gtest/gtest.h>

#include <apps/openmw/mwmechanics/spellutil.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadmgef.hpp>

namespace MWMechanics {
namespace {
/// **An effect shows its own static at each moment, and the game's default where it names none**, each moment by
/// itself.
TEST(MWMechanicsSpellUtilTest, anEffectThatNamesNoStaticShowsTheDefault) {
    ESM::MagicEffect effect;
    effect.mBolt = ESM::RefId::stringRefId("frost_bolt");
    const EffectStatics bolt = getEffectStatics(effect);
    EXPECT_EQ(bolt.mCasting, ESM::RefId::stringRefId("VFX_DefaultCast"));
    EXPECT_EQ(bolt.mBolt, ESM::RefId::stringRefId("frost_bolt"));
    EXPECT_EQ(bolt.mHit, ESM::RefId::stringRefId("VFX_DefaultHit"));
    EXPECT_EQ(bolt.mArea, ESM::RefId::stringRefId("VFX_DefaultArea"));

    effect = ESM::MagicEffect();
    effect.mCasting = ESM::RefId::stringRefId("frost_cast");
    effect.mHit = ESM::RefId::stringRefId("frost_hit");
    effect.mArea = ESM::RefId::stringRefId("frost_area");
    const EffectStatics others = getEffectStatics(effect);
    EXPECT_EQ(others.mCasting, ESM::RefId::stringRefId("frost_cast"));
    EXPECT_EQ(others.mBolt, ESM::RefId::stringRefId("VFX_DefaultBolt"));
    EXPECT_EQ(others.mHit, ESM::RefId::stringRefId("frost_hit"));
    EXPECT_EQ(others.mArea, ESM::RefId::stringRefId("frost_area"));
}
} // namespace
} // namespace MWMechanics
