#pragma once

#include <functional>
#include <mutex>
#include <type_traits>

#include <components/common/locking/mutex.hpp>
#include <components/common/vitals/label.hpp>

namespace Threads {
template <class T>
class Locked {
public:
    Locked(Mutex& mutex, std::remove_reference_t<T>& value)
        : mLock(mutex)
        , mValue(value) {}

    std::remove_reference_t<T>& get() const { return mValue.get(); }

    std::remove_reference_t<T>* operator->() const { return &get(); }

    std::remove_reference_t<T>& operator*() const { return get(); }

private:
    std::unique_lock<Mutex> mLock;
    std::reference_wrapper<std::remove_reference_t<T>> mValue;
};

/// A value reached under its lock alone.
template <class T>
class ScopeGuarded {
public:
    explicit ScopeGuarded(const Common::Label name)
        : mMutex(name) {}

    Locked<T> lock() { return Locked<T>(mMutex, mValue); }

    Locked<const T> lockConst() const { return Locked<const T>(mMutex, mValue); }

private:
    mutable Mutex mMutex;
    T mValue{};
};
} // namespace Threads
