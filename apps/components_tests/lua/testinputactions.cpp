#include <gtest/gtest.h>

#include <components/lua/inputactions.hpp>
#include <components/testing/util.hpp> // IWYU pragma: keep: the namespace this source uses whole

namespace
{
using namespace testing;
using namespace TestingOpenMW;

TEST(LuaInputActionsTest, MultiTree) {
    {
        LuaUtil::InputAction::MultiTree tree;
        auto a = tree.insert();
        auto b = tree.insert();
        auto c = tree.insert();
        auto d = tree.insert();
        EXPECT_TRUE(tree.multiEdge(c, { a, b }));
        EXPECT_TRUE(tree.multiEdge(a, { d }));
        EXPECT_FALSE(tree.multiEdge(d, { c }));
    }

    {
        LuaUtil::InputAction::MultiTree tree;
        auto a = tree.insert();
        auto b = tree.insert();
        auto c = tree.insert();
        EXPECT_TRUE(tree.multiEdge(b, { a }));
        EXPECT_TRUE(tree.multiEdge(c, { a, b }));
    }
}

TEST(LuaInputActionsTest, Registry) {
    sol::state lua;
    LuaUtil::InputAction::Registry registry;
    LuaUtil::InputAction::Info a(
        { .mKey = "a",
            .mType = LuaUtil::InputAction::Type::Boolean,
            .mL10n = "test",
            .mName = "a_name",
            .mDescription = "a_description",
            .mDefaultValue = sol::make_object(lua, false),
            .mPersistent = false }
    );
    registry.insert(a);
    LuaUtil::InputAction::Info b(
        { .mKey = "b",
            .mType = LuaUtil::InputAction::Type::Boolean,
            .mL10n = "test",
            .mName = "b_name",
            .mDescription = "b_description",
            .mDefaultValue = sol::make_object(lua, false),
            .mPersistent = false }
    );
    registry.insert(b);
    LuaUtil::Callback bindA(
        { .mFunc = lua.load("return function() return true end")(), .mHiddenData = sol::table(lua, sol::create) }
    );
    LuaUtil::Callback bindBToA(
        { .mFunc = lua.load("return function(_, _, aValue) return aValue end")(),
            .mHiddenData = sol::table(lua, sol::create) }
    );
    EXPECT_TRUE(registry.bind("a", bindA, {}));
    EXPECT_TRUE(registry.bind("b", bindBToA, { "a" }));
    registry.update(1.0);
    sol::object bValue = registry.valueOfType("b", LuaUtil::InputAction::Type::Boolean);
    EXPECT_TRUE(bValue.is<bool>());
    LuaUtil::Callback badA(
        { .mFunc = lua.load("return function() return 'not_a_bool' end")(),
            .mHiddenData = sol::table(lua, sol::create) }
    );
    EXPECT_TRUE(registry.bind("a", badA, {}));
    registry.update(1.0);
    sol::object aValue = registry.valueOfType("a", LuaUtil::InputAction::Type::Boolean);
    EXPECT_TRUE(aValue.is<bool>());
    bValue = registry.valueOfType("b", LuaUtil::InputAction::Type::Boolean);
    EXPECT_TRUE(bValue.is<bool>() && bValue.as<bool>() == aValue.as<bool>());
}
} // namespace
