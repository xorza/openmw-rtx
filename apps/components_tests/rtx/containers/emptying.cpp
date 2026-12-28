#include <cstdint>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <components/rtx/containers/emptying.hpp>

namespace Rtx
{
    namespace
    {
        struct Shape
        {
            std::uint32_t mWidth = 0;
            std::uint32_t mLevels = 1;

            bool operator==(const Shape&) const = default;
        };

        /// Says when it ends, into a list the test reads the order from.
        struct Noted
        {
            std::vector<std::int32_t>* mEnded = nullptr;
            Emptying<std::int32_t> mName;

            Noted() = default;
            Noted(std::vector<std::int32_t>& ended, const std::int32_t name)
                : mEnded(&ended)
                , mName(name)
            {
            }
            Noted(const Noted&) = delete;
            Noted& operator=(const Noted&) = delete;
            Noted(Noted&&) noexcept = default;
            Noted& operator=(Noted&&) = delete;
            ~Noted()
            {
                if (mName != 0)
                    mEnded->push_back(mName);
            }
        };

        struct Owner final
        {
            Noted mMemory;
            Noted mHandle;
            Emptying<std::uint64_t> mSize;

            Owner() = default;
            Owner(std::vector<std::int32_t>& ended, const std::int32_t memory, const std::int32_t handle)
                : mMemory(ended, memory)
                , mHandle(ended, handle)
                , mSize(64)
            {
            }
            Owner(const Owner&) = delete;
            Owner& operator=(const Owner&) = delete;
            Owner(Owner&&) noexcept = default;
            Owner& operator=(Owner&& other) noexcept
            {
                takeOver(*this, std::move(other));
                return *this;
            }
            ~Owner() = default;
        };

        /// **A move leaves a default-made value, a copy leaves the value**: a scalar at nought, a pointer at null,
        /// and a struct at its own defaults, which are not all nought.
        TEST(RtxEmptyingTest, aMoveLeavesADefaultMadeValue)
        {
            Emptying<std::uint64_t> size = 64;
            const Emptying<std::uint64_t> copied = size;
            EXPECT_EQ(copied, 64u);
            EXPECT_EQ(size, 64u);

            Emptying<std::uint64_t> taken = std::move(size);
            EXPECT_EQ(taken, 64u);
            // NOLINTNEXTLINE(bugprone-use-after-move): what the move left is what is under test.
            EXPECT_EQ(size, 0u);

            Emptying<std::uint64_t> assigned = 7;
            assigned = std::move(taken);
            EXPECT_EQ(assigned, 64u);
            // NOLINTNEXTLINE(bugprone-use-after-move): what the move left is what is under test.
            EXPECT_EQ(taken, 0u);

            // A scoped enumeration, compared by the wrapper's own operator on either side.
            enum class Kind : std::uint8_t
            {
                Plain,
                Mapped,
            };
            Emptying<Kind> kind = Kind::Mapped;
            EXPECT_TRUE(kind == Kind::Mapped);
            EXPECT_TRUE(Kind::Mapped == kind);
            EXPECT_TRUE(kind != Kind::Plain);
            const Emptying<Kind> kept = std::move(kind);
            EXPECT_TRUE(kept == Kind::Mapped);
            // NOLINTNEXTLINE(bugprone-use-after-move): what the move left is what is under test.
            EXPECT_TRUE(kind == Kind::Plain);

            const Shape described{ .mWidth = 8, .mLevels = 4 };
            Emptying<const Shape*> pointer = &described;
            EXPECT_EQ(pointer->mLevels, 4u);
            const Emptying<const Shape*> pointed = std::move(pointer);
            EXPECT_EQ(pointed, &described);
            // NOLINTNEXTLINE(bugprone-use-after-move): what the move left is what is under test.
            EXPECT_EQ(pointer, nullptr);

            Emptying<Shape> shape = described;
            EXPECT_EQ(shape->mWidth, 8u);
            const Emptying<Shape> shaped = std::move(shape);
            EXPECT_EQ(shaped.get(), described);
            // NOLINTNEXTLINE(bugprone-use-after-move): what the move left is what is under test.
            EXPECT_EQ(shape.get(), (Shape{ .mWidth = 0, .mLevels = 1 }));
        }

        /// **An assignment ends what was held in the destructor's order, before it takes the other**: the handle 2
        /// declared after the memory 1 ends first, as it does when the owner goes; the husk is a default-made owner
        /// and ends nothing; and an owner assigned to itself keeps what it holds.
        TEST(RtxEmptyingTest, anAssignmentEndsWhatWasHeldInTheDestructorsOrder)
        {
            std::vector<std::int32_t> ended;
            {
                Owner held(ended, 1, 2);
                Owner arriving(ended, 3, 4);

                held = std::move(arriving);
                EXPECT_EQ(ended, (std::vector<std::int32_t>{ 2, 1 }));
                EXPECT_EQ(held.mMemory.mName, 3);
                EXPECT_EQ(held.mHandle.mName, 4);
                EXPECT_EQ(held.mSize, 64u);
                // NOLINTNEXTLINE(bugprone-use-after-move): what the move left is what is under test.
                EXPECT_EQ(arriving.mSize, 0u);
                EXPECT_EQ(arriving.mHandle.mName, 0);

                Owner& same = held;
                held = std::move(same);
                EXPECT_EQ(ended, (std::vector<std::int32_t>{ 2, 1 }));
                EXPECT_EQ(held.mHandle.mName, 4);
            }
            EXPECT_EQ(ended, (std::vector<std::int32_t>{ 2, 1, 4, 3 }));
        }
    }
}
