#include <gtest/gtest.h>

#include <components/rtx/scene/slot.hpp>
#include <components/rtxvulkan/scene/sceneslots.hpp>
#include <components/testing/death.hpp>

namespace RtxVulkan {
namespace {
/// **A picture's slot still out when the slots are taken apart is named there.** A view that
/// outlives its renderer holds a scene for nothing, and without this nothing says so. Two
/// slots taken and given back leave nothing out; one taken and kept dies with the message.
TEST(RtxSceneSlotsTest, slotsTakenApartWithAPicturesSlotOutDie) {
    {
        SceneSlots slots;
        const Rtx::SceneSlot first = slots.add();
        const Rtx::SceneSlot second = slots.add();
        slots.drop(first);
        slots.drop(second);
    }

    TestingOpenMW::expectAssertDies(
        [] {
            SceneSlots slots;
            slots.add();
        },
        "a renderer taken apart with a picture's scene slot still out"
    );
}
} // namespace
} // namespace RtxVulkan
