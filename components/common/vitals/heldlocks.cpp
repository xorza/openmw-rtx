#include "heldlocks.hpp"

#include <algorithm>
#include <cassert>
#include <iostream>
#include <optional>
#include <ranges>
#include <span>
#include <string>

#include "label.hpp"
#include "lockorder.hpp"

namespace Common {
void HeldLocks::want(const void* const lock, const Label name, const Takes takes) {
    const std::span held = std::span(mHeld).first(mCount);
    if (std::ranges::find(held, lock, &Held::mLock) != held.end()) {
        assert(takes == Takes::Again && "a thread asks for a lock that it holds, which hangs");
        return;
    }
    for (const Held& outer : held) {
        // Two of one name may be taken in an order of their own, by their place or their number.
        if (outer.mName == name) {
            continue;
        }
        if (const std::optional<std::string> circle = mOrder.note(outer.mName, name)) {
            std::cerr << "Locks are taken in two orders, which can hang: " << *circle << std::endl;
            assert(false && "locks are taken in two orders, which can hang");
        }
    }
}

void HeldLocks::hold(const void* const lock, const Label name) {
    assert(mCount < mHeld.size() && "a thread holds more locks than it has room to tell");
    mHeld[mCount++] = Held{ .mLock = lock, .mName = name };
}

void HeldLocks::drop(const void* const lock) {
    const std::span held = std::span(mHeld).first(mCount);
    const auto last = std::ranges::find(held | std::views::reverse, lock, &Held::mLock);
    if (last == held.rend()) {
        return;
    }
    std::ranges::copy(last.base(), held.end(), last.base() - 1);
    --mCount;
}
} // namespace Common
