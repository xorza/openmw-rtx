#include <thread>

#include <gtest/gtest.h>

#include <components/testing/death.hpp>
#include <components/threads/ownedby.hpp>

namespace Threads {
namespace {
/// A guard holds the thread that built it, and takes the one that adopts it.
TEST(OwnedByTest, aGuardHoldsTheThreadThatBuiltItUntilAnotherAdoptsIt) {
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
} // namespace Threads
