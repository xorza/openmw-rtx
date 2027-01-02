#include "expectations.hpp"

#include <algorithm>
#include <cstddef>
#include <span>

#include <components/disk/filesystem.hpp>

#include "blockfile.hpp"
#include "flags.hpp"

namespace RtxTool {
Expectations::Expectations(const BlockFile& file, const FlagList flags) {
    const std::span<const Block> blocks = file.getBlocks();
    mEntries.reserve(blocks.size());
    for (const Block& block : blocks) {
        const BlockField* kind = nullptr;
        const BlockField* detail = nullptr;
        for (const BlockField& field : block.mFields) {
            const BlockField** const into
                = field.mName == "kind" ? &kind : (field.mName == "detail" ? &detail : nullptr);
            if (into == nullptr) {
                file.refuseUnknown(field, "expectation");
            }
            *into = &field;
        }
        if (kind == nullptr || detail == nullptr) {
            file.refuse(block.mLine, "an expectation names its kind and its detail");
        }

        const Vitals::Flag* const named = flagNamed(flags, kind->mValue);
        if (named == nullptr) {
            file.refuseValue(*kind, "a kind of finding");
        }

        // The entries are the blocks read so far, one each in order, so the one matched names its block.
        if (const auto earlier = std::ranges::find_if(
                mEntries,
                [&](const Expectation& entry) { return entry.mFlag == named && entry.mDetail == detail->mValue; }
            );
            earlier != mEntries.end()) {
            file.refuseRepeat(block, blocks[static_cast<std::size_t>(earlier - mEntries.begin())], "expectation");
        }

        mEntries.push_back(Expectation{ .mName = block.mName, .mFlag = named, .mDetail = detail->mValue });
    }
}

Expectations Expectations::load(Disk::FileSystem& disk, const std::filesystem::path& path, const FlagList flags) {
    return Expectations(BlockFile::load(disk, path), flags);
}

bool Expectations::expects(const Vitals::Flag& flag, const std::string_view detail) const {
    return std::ranges::any_of(mEntries, [&](const Expectation& expected) {
        return expected.mFlag == &flag && expected.mDetail == detail;
    });
}
} // namespace RtxTool
