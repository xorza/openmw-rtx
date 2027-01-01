#include "stampedrecords.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

#include <components/disk/filesystem.hpp>

#include "key.hpp"
#include "store.hpp"

namespace ContentStore {
namespace {
constexpr std::size_t sDigestBytes = sizeof(Key);

Key digestOf(const std::span<const std::byte> bytes, const RecordFileKind& kind) {
    Digest digest(kind.mName, kind.mFormat);
    digest.add(bytes);
    return digest.getKey();
}
} // namespace

void RecordFile::begin(ByteBuffer& into, const RecordFileKind& kind, const std::uint64_t signature) {
    into.clear();
    Common::putValue(into, kind.mMagic);
    Common::putValue(into, kind.mFormat);
    Common::putValue(into, signature);
}

void RecordFile::seal(ByteBuffer& into, const RecordFileKind& kind) {
    const Key digest = digestOf(into, kind);
    Common::putValue(into, digest.mHash[0]);
    Common::putValue(into, digest.mHash[1]);
}

std::optional<std::span<const std::byte>> RecordFile::bodyOf(
    const std::span<const std::byte> file,
    const RecordFileKind& kind,
    const std::uint64_t signature
) {
    if (file.size() < sDigestBytes) {
        return std::nullopt;
    }
    std::span<const std::byte> body = file.first(file.size() - sDigestBytes);
    std::span<const std::byte> tail = file.last(sDigestBytes);
    Key stated;
    std::uint32_t magic = 0;
    std::uint32_t format = 0;
    std::uint64_t signedWith = 0;
    if (!Common::takeValue(tail, stated.mHash[0]) || !Common::takeValue(tail, stated.mHash[1])
        || stated != digestOf(body, kind) || !Common::takeValue(body, magic) || magic != kind.mMagic
        || !Common::takeValue(body, format) || format != kind.mFormat || !Common::takeValue(body, signedWith)
        || signedWith != signature) {
        return std::nullopt;
    }
    return body;
}

std::optional<std::span<const std::byte>> RecordFile::read(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    const RecordFileKind& kind,
    const std::uint64_t signature,
    ByteBuffer& bytes
) {
    if (!disk.readWhole(path, bytes, sBytesMost).isOk()) {
        return std::nullopt;
    }
    return bodyOf(bytes, kind, signature);
}

RecordWrites::RecordWrites(
    Store& store,
    const std::string_view name,
    const std::chrono::steady_clock::time_point started,
    const std::chrono::steady_clock::duration every
)
    : mStore(store)
    , mName(name)
    , mEvery(every)
    , mDue((started + every).time_since_epoch().count()) {}

bool RecordWrites::claim(const std::chrono::steady_clock::time_point now) {
    std::chrono::steady_clock::rep due = mDue.load();
    return now.time_since_epoch().count() >= due
        && mDue.compare_exchange_strong(due, (now + mEvery).time_since_epoch().count());
}

void RecordWrites::hand(ByteBuffer bytes) {
    mStore.writeBeside(mName, std::move(bytes));
}
} // namespace ContentStore
