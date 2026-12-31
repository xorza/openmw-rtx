#include "headersources.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>

#include <components/contentstore/vfsstamp.hpp>
#include <components/rtx/preprocess/imagederivation.hpp>
#include <components/rtx/preprocess/passkit/headerderived.hpp>
#include <components/rtx/preprocess/sourceindex.hpp>

#include "keptsources.hpp"

namespace MWRender {
HeaderSources::HeaderSources(const VFS::Manager& vfs, Rtx::ImageDerivation& derivation, KeptSources* const kept)
    : mStamps(vfs)
    , mDerivation(derivation)
    , mKept(kept) {}

Resource::HeaderLookup HeaderSources::find(const VFS::Path::NormalizedView path) {
    if (mKept == nullptr) {
        return Resource::HeaderLookup{};
    }

    // **Stamped before the file is read**, so a file written between the stamp and the read is filed under the
    // stamp it had, which the next session's moves past. And a file written too lately for its stamp to stand
    // for it (`SourceIndex::isSettled`) is read, and what is derived of it filed under nothing.
    const std::filesystem::file_time_type stamped = std::filesystem::file_time_type::clock::now();
    const std::optional<ContentStore::VfsStamp> stamp = mStamps.stampOf(path);
    if (!stamp.has_value() || !Rtx::SourceIndex::isSettled(stamp->mModified, stamped)) {
        return Resource::HeaderLookup{};
    }
    // Its key's first word is what the sources are filed under.
    const std::uint64_t filedUnder = stamp->mKey.mHash[0];
    const std::optional<Rtx::SourceRecord> record = mKept->find(path.value(), filedUnder);
    if (!record.has_value()) {
        return Resource::HeaderLookup{ .mFound = std::nullopt, .mStamp = filedUnder };
    }
    return Resource::HeaderLookup{ .mFound
        = Resource::HeaderFound{ .mShape = record->mShape, .mDerived = new Rtx::HeaderDerived(record->mFacts) },
        .mStamp = filedUnder };
}

osg::ref_ptr<const osg::Referenced> HeaderSources::derive(const Read& read) {
    osg::ref_ptr<const Rtx::HeaderDerived> derived = mDerivation.derive(read.mTexels);
    if (mKept != nullptr && read.mStamp.has_value()) {
        mKept->file(
            read.mPath.value(), *read.mStamp, Rtx::SourceRecord{ .mShape = read.mShape, .mFacts = derived->getFacts() }
        );
    }
    return derived;
}
} // namespace MWRender
