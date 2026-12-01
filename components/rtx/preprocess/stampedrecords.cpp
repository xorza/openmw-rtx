#include "stampedrecords.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/platform/wholefile.hpp>

namespace Rtx
{
    namespace
    {
        constexpr std::size_t sDigestBytes = sizeof(ContentStore::Key);

        ContentStore::Key digestOf(const std::span<const std::byte> bytes, const RecordFileKind& kind)
        {
            ContentStore::Digest digest(kind.mName, kind.mFormat);
            digest.add(bytes);
            return digest.getKey();
        }
    }

    void RecordFile::begin(Misc::ByteBuffer& into, const RecordFileKind& kind, const std::uint64_t signature)
    {
        into.clear();
        ContentBytes::put(into, kind.mMagic);
        ContentBytes::put(into, kind.mFormat);
        ContentBytes::put(into, signature);
    }

    void RecordFile::seal(Misc::ByteBuffer& into, const RecordFileKind& kind)
    {
        const ContentStore::Key digest = digestOf(into, kind);
        ContentBytes::put(into, digest.mHash[0]);
        ContentBytes::put(into, digest.mHash[1]);
    }

    std::optional<std::span<const std::byte>> RecordFile::bodyOf(
        const std::span<const std::byte> file, const RecordFileKind& kind, const std::uint64_t signature)
    {
        if (file.size() < sDigestBytes)
            return std::nullopt;
        std::span<const std::byte> body = file.first(file.size() - sDigestBytes);
        std::span<const std::byte> tail = file.last(sDigestBytes);
        ContentStore::Key stated;
        std::uint32_t magic = 0;
        std::uint32_t format = 0;
        std::uint64_t signedWith = 0;
        if (!ContentBytes::take(tail, stated.mHash[0]) || !ContentBytes::take(tail, stated.mHash[1])
            || stated != digestOf(body, kind) || !ContentBytes::take(body, magic) || magic != kind.mMagic
            || !ContentBytes::take(body, format) || format != kind.mFormat || !ContentBytes::take(body, signedWith)
            || signedWith != signature)
            return std::nullopt;
        return body;
    }

    std::optional<std::span<const std::byte>> RecordFile::read(const std::filesystem::path& path,
        const RecordFileKind& kind, const std::uint64_t signature, Misc::ByteBuffer& bytes)
    {
        if (!Platform::readWhole(path, bytes, sBytesMost).isOk())
            return std::nullopt;
        return bodyOf(bytes, kind, signature);
    }

    RecordWrites::RecordWrites(ContentStore::Store& store, const std::string_view name,
        const std::chrono::steady_clock::time_point started, const std::chrono::steady_clock::duration every)
        : mStore(store)
        , mName(name)
        , mEvery(every)
        , mDue((started + every).time_since_epoch().count())
    {
    }

    bool RecordWrites::claim(const std::chrono::steady_clock::time_point now)
    {
        std::chrono::steady_clock::rep due = mDue.load();
        return now.time_since_epoch().count() >= due
            && mDue.compare_exchange_strong(due, (now + mEvery).time_since_epoch().count());
    }

    void RecordWrites::hand(Misc::ByteBuffer bytes)
    {
        mStore.writeBeside(mName, std::move(bytes));
    }
}
