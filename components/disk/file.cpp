#include "file.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <system_error>
#include <utility>

#include <components/common/language/result.hpp>
#include <components/common/vitals/deed.hpp>
#include <components/common/vitals/threadvitals.hpp>
#include <components/platform/file.hpp>

#include "filetable.hpp"

namespace Disk {
File::File(Platform::File::ScopedHandle handle, FileTable& files, FileTable::Row& row)
    : mFiles(&files)
    , mRow(&row)
    , mHandle(std::move(handle)) {
    files.countOpened();
}

Result<std::size_t, std::error_code> File::readAt(
    const std::uint64_t offset,
    const std::span<std::byte> into
) const noexcept {
    constexpr std::memory_order relaxed = std::memory_order_relaxed;
    Common::Stretch read(Common::Doing::Call, "read");
    read.setSubject(mRow->mIndex);
    read.setAt(offset);

    Platform::File::CachedRead cached;
    if (mRow->mTellsCached.load(relaxed)) {
        cached = Platform::File::readCachedAt(mHandle, offset, into.data(), into.size());
        if (!cached.mIsTold) {
            mRow->mTellsCached.store(false, relaxed);
        }
    }
    std::size_t done = cached.mBytes;
    if (done < into.size()) {
        const std::span<std::byte> rest = into.subspan(done);
        const Result<std::size_t, std::error_code> waited
            = Platform::File::readAt(mHandle, offset + done, rest.data(), rest.size());
        if (!waited.isOk()) {
            mFiles->countFailure(*mRow, waited.error());
            return waited;
        }
        done += waited.value();
        if (cached.mIsTold) {
            mRow->mDriveBytes.fetch_add(waited.value(), relaxed);
        }
    }
    read.setBytes(done);
    mRow->mReads.fetch_add(1, relaxed);
    mRow->mReadBytes.fetch_add(done, relaxed);
    return done;
}

Result<std::uint64_t, std::error_code> File::size() const noexcept {
    const Result<std::uint64_t, std::error_code> size = Platform::File::size(mHandle);
    if (!size.isOk()) {
        mFiles->countFailure(*mRow, size.error());
    }
    return size;
}
} // namespace Disk
