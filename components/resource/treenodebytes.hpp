#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace Resource
{
    /// An allocator that adds the bytes each request asks for to a count its maker owns.
    template <class Value>
    class RequestCountingAllocator
    {
    public:
        using value_type = Value;

        explicit RequestCountingAllocator(std::uint64_t& asked) noexcept
            : mAsked(&asked)
        {
        }

        template <class Other>
        // A container rebinds its allocator to its node by this conversion, which the standard asks to be implicit.
        // NOLINTNEXTLINE(google-explicit-constructor)
        RequestCountingAllocator(const RequestCountingAllocator<Other>& other) noexcept
            : mAsked(other.mAsked)
        {
        }

        Value* allocate(const std::size_t count)
        {
            *mAsked += std::uint64_t{ count } * sizeof(Value);
            return std::allocator<Value>().allocate(count);
        }

        void deallocate(Value* const block, const std::size_t count) noexcept
        {
            std::allocator<Value>().deallocate(block, count);
        }

        template <class Other>
        bool operator==(const RequestCountingAllocator<Other>& other) const noexcept
        {
            return mAsked == other.mAsked;
        }

    private:
        template <class Other>
        friend class RequestCountingAllocator;

        std::uint64_t* mAsked;
    };

    /// `Tree` with a `RequestCountingAllocator` in its allocator's place: a set's or a map's, each with its `multi`
    /// kin.
    template <class Tree>
    struct RequestCounted;

    template <template <class...> class Set, class Key, class Compare>
    struct RequestCounted<Set<Key, Compare, std::allocator<Key>>>
    {
        using Type = Set<Key, Compare, RequestCountingAllocator<Key>>;
    };

    template <template <class...> class Map, class Key, class Mapped, class Compare>
    struct RequestCounted<Map<Key, Mapped, Compare, std::allocator<std::pair<const Key, Mapped>>>>
    {
        using Type = Map<Key, Mapped, Compare, RequestCountingAllocator<std::pair<const Key, Mapped>>>;
    };

    /// **What one node of `Tree` asks of the allocator**, a `std::set`, a `std::map` or a `multi` kin of either: how
    /// an entry's count states a tree, a node a value, as it states a list by its capacity. A node's type is the
    /// library's own, so one tree of the same kind is made with an allocator that counts what it is asked
    /// (`RequestCountingAllocator`) and given one value: its node is the node of `Tree`, whose layout no allocator of
    /// plain pointers changes. Asked once a kind. What a value holds past its node, a string its text, is the
    /// caller's to add.
    ///
    /// Refused: a struct that mirrors the node, as Chromium's
    /// [`EstimateTreeMemoryUsage`](https://chromium.googlesource.com/chromium/src/+/main/base/trace_event/memory_usage_estimator.h)
    /// models libc++'s, which is each library's own: a node of `std::set<std::uint32_t>` is 40 bytes in libstdc++ and
    /// 32 by that model. The probe's block asked of the heap (`Platform::blockBytes`): glibc gives a free chunk whole
    /// where a split would leave less than its smallest, sixteen bytes more, and the one block that met such a chunk
    /// would state them for every node of its kind.
    template <class Tree>
        requires std::default_initializable<typename Tree::value_type>
        && requires { typename RequestCounted<Tree>::Type; }
    std::uint64_t treeNodeBytes()
    {
        static const std::uint64_t sBytes = [] {
            std::uint64_t asked = 0;
            typename RequestCounted<Tree>::Type probe{ RequestCountingAllocator<typename Tree::value_type>(asked) };
            // A library may ask for the empty tree's end node, before any value's.
            const std::uint64_t empty = asked;
            probe.emplace();
            return asked - empty;
        }();
        return sBytes;
    }
}
