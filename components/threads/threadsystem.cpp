#include "threadsystem.hpp"

#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <vector>

#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/label.hpp>
#include <components/common/vitals/roletallies.hpp>
#include <components/common/vitals/threadslot.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/debug/debuglog.hpp>
#include <components/platform/process.hpp>
#include <components/platform/thread.hpp>

namespace Threads {
ThreadSystem::ThreadSystem(const std::size_t cpus, Common::DeedLog* const log)
    : mCpus(cpus)
    , mLog(log)
    , mOwnClock(Platform::clockOfThisThread())
    , mOwn(
          "main",
          Platform::Process::currentThreadId(),
          roleOf("main").mTallies,
          { .mOrder = mLockOrder, .mLog = mLog },
          mOwnClock.get()
      ) {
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

namespace {
std::optional<std::chrono::nanoseconds> readyOf(const std::int64_t count) {
    return count < 0 ? std::nullopt : std::optional(std::chrono::nanoseconds(count));
}
} // namespace

void ThreadSystem::read(std::vector<RoleFigures>& into) const {
    into.clear();
    const std::scoped_lock lock(mRolesMutex);
    for (const std::unique_ptr<Role>& role : mRoles) {
        into.push_back(
            { .mRole = role->mName,
                .mAlive = role->mAlive.load(std::memory_order_relaxed),
                .mStarted = role->mStarted.load(std::memory_order_relaxed),
                .mRan = std::chrono::nanoseconds(role->mRan.load(std::memory_order_relaxed)),
                .mReady = readyOf(role->mReady.load(std::memory_order_relaxed)),
                .mTallies = &role->mTallies }
        );
    }
}

ThreadSystem::BatchNote::BatchNote(const Common::Label name, const std::size_t hands)
    : mName(name)
    , mHands(hands)
    , mBegan(std::chrono::steady_clock::now()) {}

ThreadSystem::BatchNote::~BatchNote() {
    const Common::Deed deed{ .mDoing = Common::Doing::Batch,
        .mLabel = mName,
        .mBegan = mBegan,
        .mTook = std::chrono::steady_clock::now() - mBegan };
    for (std::size_t hand = 0; hand < mHands; ++hand) {
        Common::ThreadVitals::noteHere(deed);
    }
}

ThreadSystem::Noting::Noting(Role& role, const Common::ThreadVitals::Shared& shared)
    : mRole(role)
    , mVitals(role.mName, Platform::Process::currentThreadId(), role.mTallies, shared) {
    mRole.mStarted.fetch_add(1, std::memory_order_relaxed);
    mRole.mAlive.fetch_add(1, std::memory_order_relaxed);
}

ThreadSystem::Noting::~Noting() {
    mRole.mRan.fetch_add(Platform::cpuTimeOfThisThread().count(), std::memory_order_relaxed);
    if (const std::optional<std::chrono::nanoseconds> ready = Platform::clockOfThisThread()->read().mReady) {
        std::int64_t before = mRole.mReady.load(std::memory_order_relaxed);
        while (!mRole.mReady.compare_exchange_weak(
            before, std::max<std::int64_t>(before, 0) + ready->count(), std::memory_order_relaxed
        )) {
        }
    }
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
