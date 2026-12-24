#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/common/index.hpp>
#include <components/rtx/common/slots.hpp>
#include <components/rtxvulkan/device/bringup/device.hpp>
#include <components/rtxvulkan/device/bringup/timeline.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>

#include "batch.hpp"
#include "blockedbuffer.hpp"
#include "frameslots.hpp"
#include "growablebuffer.hpp"
#include "uploads.hpp"

namespace Rtx
{
    /// One host-side table and one device copy of it per frame in flight. A copy is behind because
    /// something wrote a row, and for no other reason: `write` marks the row owed by every copy and `sync`
    /// pays one copy's debt, in one place, where a debt derived from the scene's change lists replayed at
    /// every table failed silently as a frame of wrong geometry. The host rows are the truth, so a row is
    /// computed once however many copies take it.
    ///
    /// @tparam I the scene table's row it is written at (`RowIndex`).
    template <class Row, class I>
    class SlotTable
    {
    public:
        /// @param slots how many frames may be in flight, and so how many copies there are.
        /// @param usage what the device does with the copies.
        /// @param name a literal, which every copy keeps (`GrowableBuffer`).
        SlotTable(const Device& device, std::uint32_t slots, VkBufferUsageFlags usage, const char* name)
            : mCopies(slots, [&](FrameSlot) { return GrowableBuffer(device, BufferKind::HostWritten, usage, name); })
            , mOwed(slots)
        {
        }

        std::size_t size() const { return mRows.size(); }

        RowSpan<const Row, I> getRows() const { return RowSpan<const Row, I>(std::span<const Row>(mRows)); }

        /// The row at `at`, to be written. Owed by every copy from here on, including the one
        /// about to be synced: a caller that writes a row and syncs is a caller whose copy has it.
        Row& write(const I at)
        {
            assert(at.at() < mRows.size() && "a row past the end of the table; grow it first");

            for (RowDebt<I>& owed : mOwed.live())
                owed.owe(std::span<const I>(&at, 1));

            ++mWrites;
            return mRows[at.at()];
        }

        /// `row` at `at` where its bytes differ from the row there, and nothing where they do not: a
        /// row rewritten as it was owes no copy anything and leaves `getWrites` where it was.
        void writeChanged(const I at, const Row& row)
        {
            static_assert(std::is_trivially_copyable_v<Row>);
            assert(at.at() < mRows.size() && "a row past the end of the table; grow it first");

            // A row is written again only where its bytes, which the upload copies, moved.
            // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison)
            if (std::memcmp(&mRows[at.at()], &row, sizeof(Row)) != 0)
                write(at) = row;
        }

        /// How many times the rows were written or grown: a count that moves whenever the host rows do, for
        /// an owner that keeps what it built from them and asks whether that is still them. A copy remade
        /// empty owes everything and moves nothing here.
        std::uint64_t getWrites() const { return mWrites; }

        /// Makes the table `rows` long, value-initialising what is appended. What is appended is
        /// owed and what was already there is not. Never shorter: every table of these is sized
        /// by scene rows, which are recycled and never taken away, or by a constant.
        void grow(std::size_t rows)
        {
            const std::size_t had = mRows.size();
            assert(rows >= had && "a table shrank, and a copy owing a row past the new end would read past it");
            if (rows == had)
                return;

            mRows.resize(rows);

            mAppended.clear();
            mAppended.reserve(rows - had);
            for (std::size_t at = had; at < rows; ++at)
                mAppended.push_back(I(static_cast<std::uint32_t>(at)));

            for (RowDebt<I>& owed : mOwed.live())
                owed.owe(mAppended);
            ++mWrites;
        }

        /// Makes the host rows and every copy room for `rows`, so no `sync` up to there makes a copy
        /// again: for a table that grows on the frame path and whose reach is known when it is
        /// opened. Adds no row; a copy made here is empty and owes everything.
        void reserve(std::size_t rows)
        {
            mRows.reserve(rows);
            for (std::uint32_t slot = 0; slot < mCopies.count(); ++slot)
                if (mCopies.at(FrameSlot{ slot }).ensure(std::max(rows * sizeof(Row), sizeof(Row))))
                    mOwed.at(FrameSlot{ slot }).oweEverything();
        }

        /// Whether `slot`'s copy would change if it were synced now — what an early return asks,
        /// because a copy can carry a debt from frames ago while the scene stands still.
        bool owes(FrameSlot slot) const { return mOwed.at(slot).owesAnything(); }

        /// Writes what `slot`'s copy owes through `uploads` and clears the debt: the rows in order,
        /// adjacent ones as one run. A buffer a growth displaced buries itself, because a frame in
        /// flight may still be reading it.
        void sync(FrameSlot slot, Uploads& uploads)
        {
            GrowableBuffer& copy = mCopies.at(slot);
            RowDebt<I>& owed = mOwed.at(slot);
            const VkDeviceSize needed = mRows.size() * sizeof(Row);

            // `finishReads` waited out the frame before last, which read the copy about to be written,
            // before this placement began; a mapped write asserts that it did.

            // A copy made again is empty whatever the debt says. A byte where the table is empty, because a
            // descriptor with nothing bound is undefined rather than blank.
            if (copy.ensure(std::max(needed, VkDeviceSize{ 1 })))
                owed.oweEverything();

            mRuns.clear();
            if (owed.owesEverything())
                appendRun(mRuns, CopyRun{ .mFrom = 0, .mTo = 0, .mSize = needed });
            else
            {
                mOrder.clear();
                for (const I row : owed.getRows())
                    mOrder.push_back(row.at());
                std::sort(mOrder.begin(), mOrder.end());
                assert(
                    (mOrder.empty() || mOrder.back() < mRows.size()) && "a debt naming a row the table no longer has");
                appendRowRuns(mOrder, sizeof(Row), mRuns);
            }

            uploads.writeRuns(copy.get(), std::as_bytes(std::span<const Row>(mRows)), mRuns);
            owed.settle();
        }

        /// Where `slot`'s copy is, as a recording takes it — `Buffer::addressFor`.
        VkDeviceAddress addressFor(FrameSlot slot) const { return mCopies.at(slot).get().addressFor(); }

        /// Waits until nothing on the queue reads `slot`'s copy, ahead of the `sync` that writes it.
        void finishReads(FrameSlot slot) const
        {
            mCopies.at(slot).get().waitIdle("a submit still reading a table's copy");
        }

        VkDeviceSize getBytes() const
        {
            VkDeviceSize total = 0;
            for (const GrowableBuffer& copy : mCopies.live())
                total += copy.get().getSize();

            return total;
        }

        // Read by the tests and by nothing else.
        /// What one copy's buffer occupies, which says whether it keeps growing.
        VkDeviceSize getCopyBytes(FrameSlot slot) const { return mCopies.at(slot).get().getSize(); }

        /// One copy's buffer, for a test that copies what it holds back out.
        const Buffer& getCopy(FrameSlot slot) const { return mCopies.at(slot).get(); }

        /// What `slot` would write if it were synced now, which says whether the bookkeeping is
        /// right rather than whether the picture is.
        std::span<const I> getOwed(FrameSlot slot) const { return mOwed.at(slot).getRows(); }

        bool owesEverything(FrameSlot slot) const { return mOwed.at(slot).owesEverything(); }

    private:
        std::vector<Row> mRows;
        PerSlot<GrowableBuffer> mCopies;
        PerSlot<RowDebt<I>> mOwed;

        /// Cleared and refilled by `grow`, never freed: the rows one growth appended.
        std::vector<I> mAppended;

        /// Cleared and refilled by `sync`, never freed: a debt's rows in order, and the runs they make.
        std::vector<std::uint32_t> mOrder;
        std::vector<CopyRun> mRuns;

        std::uint64_t mWrites = 0;
    };

    /// One run of blocks per frame in flight, and what each copy has yet to be told —
    /// `SlotTable`'s sibling for a table whose truth is the scene's, so the caller says how to read
    /// a run and this says which are owed.
    ///
    /// @tparam I the scene table's row each run is owed by (`RowIndex`).
    /// @tparam Blocks a copy: a `BlockedBuffer`, with the table of its blocks a shader resolves an id through, or a
    ///         `BlockRun` where its owner joins the copies' blocks into a table of its own (`JoinedBlocks`).
    template <class I, class Blocks = BlockedBuffer>
    class SlotBlocks
    {
    public:
        /// @param slots how many copies a scene keeps; the rest as a copy's own (`BlockRun`).
        SlotBlocks(const Device& device, std::uint32_t slots, std::uint32_t blockSize, std::uint32_t stride,
            VkBufferUsageFlags usage, std::string_view name)
            : mCopies(slots, [&](FrameSlot) { return Blocks(device, blockSize, stride, usage, name); })
            , mOwed(slots)
        {
        }

        /// How many copies a scene keeps, and so how many frames may trace it at once.
        std::uint32_t count() const { return mCopies.count(); }

        /// Makes room in every copy for `elements`. Nothing already written moves, which is what a
        /// block table is for, so this owes nothing on its own.
        void reserve(Batch& batch, std::uint32_t elements)
        {
            for (Blocks& copy : mCopies.live())
                copy.reserve(batch, elements);
        }

        /// Says that `at`'s run has changed, so every copy owes it — once, however often it is
        /// named before that copy is filled.
        void write(I at)
        {
            for (SlotSet<I>& owed : mOwed.live())
                owed.addMakingRoom(at);
        }

        void write(std::span<const I> runs)
        {
            for (const I at : runs)
                write(at);
        }

        /// Says that `slot`'s copy holds everything there is to hold, which is what a load ends
        /// with: a load writes every copy through `at` and this is what tells the account.
        void settle(FrameSlot slot) { mOwed.at(slot).clear(); }

        /// Writes the runs `slot`'s copy owes and clears the debt.
        ///
        /// @param fill `void(I at, Blocks& into)`, which copies that one run in. Called
        ///        once per owed run and never for a run this copy already has.
        template <class Fill>
        void sync(FrameSlot slot, Fill&& fill)
        {
            SlotSet<I>& owed = mOwed.at(slot);
            for (const I at : owed.getSlots())
                fill(at, mCopies.at(slot));

            owed.clear();
        }

        /// One copy, written or read behind the account's back, because an arrival fills every
        /// copy whole and then says so with `settle`. Per-frame writes go through `write` and
        /// `sync`.
        Blocks& at(FrameSlot slot) { return mCopies.at(slot); }
        const Blocks& at(FrameSlot slot) const { return mCopies.at(slot); }

        VkDeviceSize getBytes() const
        {
            VkDeviceSize total = 0;
            for (const Blocks& copy : mCopies.live())
                total += copy.getBytes();

            return total;
        }

        // Read by the tests and by nothing else.
        std::span<const I> getOwed(FrameSlot slot) const { return mOwed.at(slot).getSlots(); }

    private:
        PerSlot<Blocks> mCopies;

        /// A set and not a `RowDebt`, because a block table's data is the scene's and there is no
        /// "everything" here to owe. Cleared and refilled, never freed.
        PerSlot<SlotSet<I>> mOwed;
    };
}
