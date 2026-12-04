#pragma once

#include <algorithm>
#include <cstdint>
#include <functional>
#include <vector>

namespace Resource
{
    /// The shared blocks one entry's count has met. A block several objects of the entry hold by a reference count is
    /// counted where the first of them states it and nowhere after, as Servo's `MallocConditionalSizeOf` measures an
    /// `Rc` "only if it hasn't been seen before"
    /// ([malloc_size_of](https://github.com/servo/servo/blob/main/components/malloc_size_of/lib.rs)). It lives for
    /// one count and holds no more than the entry has shared blocks.
    class SeenBlocks
    {
    public:
        /// Whether `block` is one this count had not met, which it has from now on. Null is no block and never met.
        bool meets(const void* const block)
        {
            if (block == nullptr)
                return false;
            const auto at = std::ranges::lower_bound(mBlocks, block, std::less<>());
            if (at != mBlocks.end() && *at == block)
                return false;
            mBlocks.insert(at, block);
            return true;
        }

    private:
        /// In the order `std::less` gives pointers.
        std::vector<const void*> mBlocks;
    };

    /// **An object of a cached entry states the heap it holds past its own block**, since only its type knows what
    /// that is: a controller its key lists, a deriver's user object what it derived. The entry's count
    /// (`resource/entrybytes.hpp`) adds each object's block itself and asks this of every callback, user object and
    /// particle operator it meets, as Firefox's reporters ask each class a `SizeOfExcludingThis`
    /// ([memory reporting](https://firefox-source-docs.mozilla.org/performance/memory/memory_reporting.html)) and
    /// Unreal each object a `GetResourceSizeEx`. An object that holds nothing more does not implement it.
    class HeldBytes
    {
    public:
        /// The bytes this holds past its own block. What it shares by a reference count it states where `seen` meets
        /// the block for the first time.
        virtual std::uint64_t getHeldBytes(SeenBlocks& seen) const = 0;

    protected:
        ~HeldBytes() = default;
    };
}
