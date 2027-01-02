#include "lockorder.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstddef>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <string>

#include "label.hpp"

namespace Common {
std::optional<std::string> LockOrder::note(const Label outer, const Label inner) {
    assert(outer != inner);
    const std::size_t from = rowOf(outer);
    const std::size_t to = rowOf(inner);
    std::atomic<bool>& isUnder = mUnder[from][to];
    if (isUnder.load(std::memory_order_relaxed)) {
        return std::nullopt;
    }

    const std::scoped_lock lock(mGrows);
    if (std::optional<std::string> back = findWay(to, from)) {
        return std::format("\"{}\" > {}", outer.getText(), *back);
    }
    isUnder.store(true, std::memory_order_relaxed);
    return std::nullopt;
}

std::size_t LockOrder::findRow(const Label name, const std::size_t count) const {
    const std::span known = std::span(mNames).first(count);
    return static_cast<std::size_t>(std::ranges::find(known, name) - known.begin());
}

std::size_t LockOrder::rowOf(const Label name) {
    std::size_t count = mCount.load(std::memory_order_acquire);
    std::size_t row = findRow(name, count);
    if (row < count) {
        return row;
    }
    const std::scoped_lock lock(mGrows);
    count = mCount.load(std::memory_order_relaxed);
    row = findRow(name, count);
    if (row == count) {
        assert(count < sNamesMost && "more kinds of locks than the order has room for");
        mNames[count] = name;
        mCount.store(count + 1, std::memory_order_release);
    }
    return row;
}

std::optional<std::string> LockOrder::findWay(const std::size_t from, const std::size_t to) const {
    const std::size_t count = mCount.load(std::memory_order_relaxed);
    // Breadth first from the end, so each row met knows the next on its way there.
    std::array<std::optional<std::size_t>, sNamesMost> next{};
    std::array<std::size_t, sNamesMost> queue{};
    std::size_t queued = 0;
    queue[queued++] = to;
    next[to] = to;
    for (std::size_t at = 0; at < queued && !next[from].has_value(); ++at) {
        for (std::size_t row = 0; row < count; ++row) {
            if (!next[row].has_value() && mUnder[row][queue[at]].load(std::memory_order_relaxed)) {
                next[row] = queue[at];
                queue[queued++] = row;
            }
        }
    }
    if (!next[from].has_value()) {
        return std::nullopt;
    }
    std::string way = std::format("\"{}\"", mNames[from]->getText());
    for (std::size_t at = from; at != to;) {
        at = *next[at];
        way += std::format(" > \"{}\"", mNames[at]->getText());
    }
    return way;
}
} // namespace Common
