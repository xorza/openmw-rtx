#include "sceneslots.hpp"

#include <cassert>
#include <exception>
#include <utility>

#include "devicescene.hpp"

namespace RtxVulkan {
SceneSlots::SceneSlots() = default;

SceneSlots::~SceneSlots() {
    assert(
        (std::uncaught_exceptions() > 0 || mViews.getLiveCount() == 0)
        && "a renderer taken apart with a picture's scene slot still out"
    );
}

Rtx::SceneSlot SceneSlots::add() {
    return Rtx::SceneSlot::view(mViews.take(nullptr).at());
}

void SceneSlots::drop(const Rtx::SceneSlot slot) {
    assert(!slot.isWorld() && "the world's slot given back");
    assert(slot.getViewIndex() < mViews.size() && "a scene slot nothing handed out");
    assert(mViews.isLive(ViewRow(slot.getViewIndex())) && "a scene given back twice");

    clear(slot);
    mViews.free(ViewRow(slot.getViewIndex()));
}

void SceneSlots::clear(const Rtx::SceneSlot slot) {
    slotAt(slot).reset();
}

DeviceScene& SceneSlots::hold(const Rtx::SceneSlot slot, std::unique_ptr<DeviceScene> scene) {
    std::unique_ptr<DeviceScene>& held = slotAt(slot);
    assert(held == nullptr && "a scene put over another");
    held = std::move(scene);
    return *held;
}

const std::unique_ptr<DeviceScene>& SceneSlots::slotAt(const Rtx::SceneSlot slot) const {
    if (slot.isWorld()) {
        return mWorld;
    }

    assert(slot.getViewIndex() < mViews.size() && "a scene slot nothing handed out");
    return mViews.at(ViewRow(slot.getViewIndex()));
}

std::unique_ptr<DeviceScene>& SceneSlots::slotAt(const Rtx::SceneSlot slot) {
    // The const lookup's answer, on an object the caller holds mutable: one lookup for both overloads.
    return const_cast<std::unique_ptr<DeviceScene>&>(std::as_const(*this).slotAt(slot));
}

const DeviceScene* SceneSlots::find(const Rtx::SceneSlot slot) const {
    return slotAt(slot).get();
}

DeviceScene* SceneSlots::find(const Rtx::SceneSlot slot) {
    return slotAt(slot).get();
}

const DeviceScene& SceneSlots::at(const Rtx::SceneSlot slot) const {
    const DeviceScene* held = find(slot);
    assert(held != nullptr && "a scene slot nothing holds");
    return *held;
}

DeviceScene& SceneSlots::at(const Rtx::SceneSlot slot) {
    // The const lookup's answer, on an object the caller holds mutable: one lookup for both overloads.
    return const_cast<DeviceScene&>(std::as_const(*this).at(slot));
}
} // namespace RtxVulkan
