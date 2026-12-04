#pragma once

#include <algorithm>
#include <concepts>
#include <cstdint>
#include <functional>
#include <string>
#include <type_traits>
#include <vector>

#include <osg/Object>

#include <components/platform/heap.hpp>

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
    /// that is: a controller its key lists, an emitter the parts it shoots with, a deriver's user object what it
    /// derived. The entry's count (`resource/entrybytes.hpp`) adds each object's block itself and asks this of every
    /// node, drawable, callback, user object and particle operator it meets, as Firefox's reporters ask each class a
    /// `SizeOfExcludingThis`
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

    /// The block of `object`, made by a plain `new` as every reference-counted object of the graph and every NIF
    /// record is: the cast finds where the whole object begins, whichever base it is held by. Null has none. Not
    /// asked of an `osg::Object`, which holds a name past its block: `objectBytes` states both.
    template <class Object>
        requires std::is_polymorphic_v<Object> && (!std::derived_from<Object, osg::Object>)
    std::uint64_t blockOf(const Object* const object)
    {
        return object == nullptr ? 0 : std::uint64_t{ Platform::blockBytes(dynamic_cast<const void*>(object)) };
    }

    /// The heap a string holds, none while its text fits the string itself.
    inline std::uint64_t textBytes(const std::string& text)
    {
        return text.capacity() > std::string().capacity() ? std::uint64_t{ text.capacity() } + 1 : 0;
    }

    /// What an object of the graph is by itself: its block, found as `blockOf` finds one, and its name's text. Null
    /// is nothing.
    inline std::uint64_t objectBytes(const osg::Object* const object)
    {
        return object == nullptr
            ? 0
            : std::uint64_t{ Platform::blockBytes(dynamic_cast<const void*>(object)) } + textBytes(object->getName());
    }

    /// What `object` states it holds past its block, nothing where its type states none.
    template <class Object>
        requires std::is_polymorphic_v<Object>
    std::uint64_t heldBy(const Object* const object, SeenBlocks& seen)
    {
        const auto* const holder = dynamic_cast<const HeldBytes*>(object);
        return holder == nullptr ? 0 : holder->getHeldBytes(seen);
    }

    /// What `object` takes whole, itself and what it holds past that, as Firefox's `SizeOfIncludingThis`: how a
    /// holder states an object it owns that the entry's count cannot reach. Nothing where `seen` met the object
    /// before, since a reference count lets two holders own one, and nothing of null.
    inline std::uint64_t wholeBytes(const osg::Object* const object, SeenBlocks& seen)
    {
        return seen.meets(dynamic_cast<const void*>(object)) ? objectBytes(object) + heldBy(object, seen) : 0;
    }
}
