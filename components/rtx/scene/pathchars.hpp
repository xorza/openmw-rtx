#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include <components/rtx/containers/runs.hpp>

namespace Rtx
{
    /// **The characters of the paths a table names, each kept once**, in blocks that never move: a view of a kept path
    /// stays good until the path is given back, whatever is kept or given back meanwhile, so a row and a lookup both
    /// name the one copy where each held a string of its own, two taken from the heap for every file a cell brought.
    /// Blocks and not one buffer, which a growth would move under every view.
    class PathChars
    {
    public:
        /// The most characters one path has: a block's, since no path straddles two.
        static constexpr std::uint32_t sBlock = 1u << 16;

        /// A kept path: where it stands, and what `release` takes to give it back.
        struct Kept
        {
            std::string_view mPath;
            Run mRun;
        };

        /// Blocks for `chars` characters, so no path kept up to them takes a block from the heap.
        void reserve(std::size_t chars);

        /// A copy of `path`, at most `sBlock` characters, that stands until its run is released. An empty path is kept
        /// as no run.
        Kept keep(std::string_view path);

        /// Gives back the room of a path `keep` answered with `run`; no view of it is read again.
        void release(Run run);

        /// How many characters stand kept.
        std::uint32_t getUsed() const { return mRuns.getUsed(); }

    private:
        using Block = std::array<char, sBlock>;

        std::vector<std::unique_ptr<Block>> mBlocks;
        RunAllocator mRuns{ sBlock };
    };
}
