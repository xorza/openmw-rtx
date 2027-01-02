#include "threadsystem.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <memory>
#include <mutex>
#include <system_error>
#include <vector>

#include <components/common/vitals/label.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/threadslot.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/debug/debuglog.hpp>
#include <components/platform/thread.hpp>

namespace Threads {
ThreadSystem::ThreadSystem(const std::size_t cpus)
    : mCpus(cpus)
    , mOwnClock(Platform::clockOfThisThread())
    , mOwn("main", roleOf("main").mTallies, mOwnClock.get()) {
    assert(cpus >= 1 && "a process with no CPU");
}

ThreadSystem::~ThreadSystem() {
    assert(mRunning.load(std::memory_order_acquire) == 0 && "a thread outlived what started it");
}

ThreadSystem::Role& ThreadSystem::roleOf(const Common::Label name) {
    const std::scoped_lock lock(mRolesMutex);
    mRoles.reserve(sRolesMost);
    const auto named = std::ranges::find(mRoles, name, [](const std::unique_ptr<Role>& role) { return role->mName; });
    if (named != mRoles.end()) {
        return **named;
    }
    if (mRoles.size() == sRolesMost) {
        return *mRoles.back();
    }
    const bool isLast = mRoles.size() + 1 == sRolesMost;
    return *mRoles.emplace_back(std::make_unique<Role>(isLast ? Common::RoleTallies::sOthers : name));
}

void ThreadSystem::read(std::vector<RoleFigures>& into) const {
    into.clear();
    const std::scoped_lock lock(mRolesMutex);
    for (const std::unique_ptr<Role>& role : mRoles) {
        into.push_back(
            { .mRole = role->mName,
                .mAlive = role->mAlive.load(std::memory_order_relaxed),
                .mStarted = role->mStarted.load(std::memory_order_relaxed),
                .mRan = std::chrono::nanoseconds(role->mRan.load(std::memory_order_relaxed)),
                .mTallies = &role->mTallies }
        );
    }
}

ThreadSystem::Noting::Noting(Role& role)
    : mRole(role)
    , mVitals(role.mName, role.mTallies) {
    mRole.mStarted.fetch_add(1, std::memory_order_relaxed);
    mRole.mAlive.fetch_add(1, std::memory_order_relaxed);
}

ThreadSystem::Noting::~Noting() {
    mRole.mRan.fetch_add(Platform::cpuTimeOfThisThread().count(), std::memory_order_relaxed);
    mRole.mAlive.fetch_sub(1, std::memory_order_relaxed);
}

std::size_t ThreadSystem::countHands(const Hands hands, const std::size_t count) const {
    std::size_t most = mCpus;
    switch (hands) {
        case Hands::Every:
            break;
        case Hands::AllButOne:
            most = mCpus - 1;
            break;
        case Hands::Half:
            most = mCpus / 2;
            break;
    }
    return std::min(std::max<std::size_t>(most, 1), count);
}

void ThreadSystem::takePriority(const Priority priority) {
    if (priority == Priority::Normal) {
        return;
    }
    if (const std::error_code refused = Platform::lowerThisThreadToIdle()) {
        Log(Debug::Warning) << "The thread \"" << Platform::nameOfThisThread()
                            << "\" stays at normal priority: " << refused.message();
        return;
    }
    if (Common::ThreadSlot* const slot = Common::ThreadVitals::slotOfThisThread()) {
        slot->setIdle();
    }
}
} // namespace Threads
