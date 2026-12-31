#include <thread>

#include <gtest/gtest.h>

#include <components/rtx/threads/ownedby.hpp>
#include <components/testing/death.hpp>

namespace Rtx {
namespace {
/// A guard holds the thread that built it, and takes the one that adopts it.
TEST(RtxOwnedByTest, aGuardHoldsTheThreadThatBuiltItUntilAnotherAdoptsIt) {
    OwnedBy owner;
    owner.check();

    std::thread other([&] {
        owner.adopt();
        owner.check();
    });
    other.join();

    TestingOpenMW::expectAssertDies([&] { owner.check(); }, "a member touched from the wrong thread");

    owner.adopt();
    owner.check();
}
} // namespace
} // namespace Rtx
