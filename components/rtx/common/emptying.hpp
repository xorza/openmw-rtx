#pragma once

#include <concepts>
#include <memory>
#include <type_traits>
#include <utility>

namespace Rtx
{
    /// **A value its owner's move leaves as a default-made one**, so an owner of handles and of what describes them
    /// defaults its move where it listed every member, and a member added and not listed left a husk that still
    /// answered for what it had given away. Read as the value it holds.
    template <class T>
        requires std::default_initializable<T> && std::is_nothrow_move_constructible_v<T>
        && std::is_nothrow_move_assignable_v<T>
    class Emptying
    {
    public:
        constexpr Emptying() = default;

        // NOLINTNEXTLINE(google-explicit-constructor): a member is set as the value it holds.
        constexpr Emptying(T value) noexcept
            : mValue(std::move(value))
        {
        }

        constexpr Emptying(const Emptying&) = default;
        constexpr Emptying& operator=(const Emptying&) = default;

        constexpr Emptying(Emptying&& other) noexcept
            : mValue(std::exchange(other.mValue, T{}))
        {
        }

        constexpr Emptying& operator=(Emptying&& other) noexcept
        {
            mValue = std::exchange(other.mValue, T{});
            return *this;
        }

        constexpr ~Emptying() = default;

        // NOLINTNEXTLINE(google-explicit-constructor): a member is read as the value it holds.
        constexpr operator const T&() const noexcept { return mValue; }

        constexpr const T& get() const noexcept { return mValue; }

        /// An enumeration held is compared by this operator and not through the conversion: MSVC finds no built-in
        /// comparison of a scoped enumeration through a class's conversion, so such a member compared equal on two
        /// compilers and did not build on the third. A number or a pointer is compared as itself, by the
        /// conversion, on all three.
        friend constexpr bool operator==(const Emptying& left, const T& right) noexcept
            requires std::is_enum_v<T>
        {
            return left.mValue == right;
        }

        /// The value's members, or what a pointer points at.
        constexpr auto operator->() const noexcept
        {
            if constexpr (std::is_pointer_v<T>)
                return mValue;
            else
                return &mValue;
        }

    private:
        T mValue{};
    };

    /// **Move assignment as the destructor and then the move constructor**, so what `into` held ends in the one
    /// order its destructor states, where a defaulted assignment ends it member by member in the order declared,
    /// the reverse. The standard's own example of an object replaced in its storage ([basic.life], "transparently
    /// replaceable"); what that asks beyond a guard against itself is asked here: no class derives from `T`, whose
    /// part of a larger object would be made as a whole one, and neither step throws.
    template <class T>
        requires std::is_final_v<T> && std::is_nothrow_move_constructible_v<T> && std::is_nothrow_destructible_v<T>
    void takeOver(T& into, std::type_identity_t<T>&& from) noexcept
    {
        if (&into == &from)
            return;
        std::destroy_at(&into);
        std::construct_at(&into, std::move(from));
    }
}
