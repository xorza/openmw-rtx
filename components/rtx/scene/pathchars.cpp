#include "pathchars.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace Rtx
{
    void PathChars::reserve(const std::size_t chars)
    {
        const std::size_t blocks = (chars + sBlock - 1) / sBlock;
        mBlocks.reserve(blocks);
        while (mBlocks.size() < blocks)
            mBlocks.push_back(std::make_unique<Block>());
    }

    PathChars::Kept PathChars::keep(const std::string_view path)
    {
        assert(path.size() <= sBlock && "a path longer than a block of them");
        if (path.empty())
            return Kept{};

        const Run run = mRuns.allocate(static_cast<std::uint32_t>(path.size()));
        const std::size_t block = run.mOffset / sBlock;
        while (mBlocks.size() <= block)
            mBlocks.push_back(std::make_unique<Block>());

        // Moved and not copied: a path read from a view of a run given back since may be laid where it stands.
        char* const into = mBlocks[block]->data() + run.mOffset % sBlock;
        std::char_traits<char>::move(into, path.data(), path.size());
        return Kept{ .mPath = std::string_view(into, path.size()), .mRun = run };
    }

    void PathChars::release(const Run run)
    {
        mRuns.release(run);
    }
}
