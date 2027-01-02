#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <optional>
#include <string>

#include "label.hpp"

namespace Common {
/// **Which lock was ever asked for under which, by their names**, of every thread it is handed to (`HeldLocks`).
///
/// Two threads that take two locks in two orders can each wait for the other for good. The names show it once both
/// orders were seen, and not only on the day that it hangs. Called from any thread.
class LockOrder {
public:
    LockOrder() = default;
    ~LockOrder() = default;
    LockOrder(const LockOrder&) = delete;
    LockOrder& operator=(const LockOrder&) = delete;

    /// `inner` is asked for under `outer`, which is another name. Where that closes a circle, the circle, as
    /// `"a" > "b" > "a"`, and it is forgotten again.
    std::optional<std::string> note(Label outer, Label inner);

    static constexpr std::size_t sNamesMost = 128;

private:
    /// Where `name` stands among the first `count`, or `count`.
    std::size_t findRow(Label name, std::size_t count) const;
    std::size_t rowOf(Label name);

    /// The names from `from` to `to`, each asked for under the one before it, or nothing where no way leads there.
    std::optional<std::string> findWay(std::size_t from, std::size_t to) const;

    /// Guards what is added. What stands is read without it.
    // NOLINTNEXTLINE(custom-lock-without-a-name): a named one would note its order here.
    std::mutex mGrows;

    // Each is written once, before the count that shows it.
    std::array<std::optional<Label>, sNamesMost> mNames{};
    std::atomic<std::size_t> mCount{ 0 };
    std::array<std::array<std::atomic<bool>, sNamesMost>, sNamesMost> mUnder{};
};
} // namespace Common
