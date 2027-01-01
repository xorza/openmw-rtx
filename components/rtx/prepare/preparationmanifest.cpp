#include "preparationmanifest.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <components/common/bytes/bytebuffer.hpp>
#include <components/common/bytes/valuebytes.hpp>
#include <components/contentstore/filestamps.hpp>
#include <components/contentstore/key.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx {
namespace {
constexpr ContentStore::RecordFileKind sKind{ .mMagic = 0x4d585452, .mFormat = 5, .mName = "prepared" }; // "RTXM"

/// The digest of the stamps of `names`, a range of the files' names, in their order.
template <class Names>
std::uint64_t digestOfNames(const Names& names, ContentStore::FileStamps& stamps) {
    ContentStore::Digest digest(sKind.mName, sKind.mFormat);
    for (const std::string& name : names) {
        digest.add(std::span<const char>(name));
        // Nought for a file that is not there: one a mod adds then moves the digest.
        const std::optional<ContentStore::VfsStamp> stamp = stamps.stampOf(VFS::Path::NormalizedView(name.c_str()));
        digest.add(stamp.has_value() ? stamp->mKey.mHash[0] : std::uint64_t{ 0 });
    }
    return digest.getKey().mHash[0];
}

/// Reads a run of indices, each below `bound`, off the front of `from` onto the end of `into`.
bool takeIndices(
    std::span<const std::byte>& from,
    const std::size_t bound,
    std::vector<std::uint32_t>& into,
    std::uint32_t& first,
    std::uint32_t& count
) {
    if (!Common::takeValue(from, count) || count > from.size() / sizeof(std::uint32_t)) {
        return false;
    }
    first = static_cast<std::uint32_t>(into.size());
    for (std::uint32_t at = 0; at < count; ++at) {
        std::uint32_t index = 0;
        if (!Common::takeValue(from, index) || index >= bound) {
            return false;
        }
        into.push_back(index);
    }
    return true;
}
} // namespace

PreparationManifest PreparationManifest::read(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    const std::uint64_t signature
) {
    // A manifest that does not read is an empty one, whatever kept it from reading.
    ByteBuffer bytes;
    const std::optional<std::span<const std::byte>> body
        = ContentStore::RecordFile::read(disk, path, sKind, signature, bytes);
    if (!body.has_value()) {
        return {};
    }

    // The layout `serialise` lays. **Every count is no larger than the bytes left could hold**, and every
    // index inside its table: the file is untrusted, and a count read whole would be a gigantic allocation.
    std::span<const std::byte> from = *body;
    std::uint32_t names = 0;
    if (!Common::takeValue(from, names) || names > from.size() / sizeof(std::uint32_t)) {
        return {};
    }

    PreparationManifest manifest;
    std::vector<char> name;
    // **A name no path of the game's spells is no manifest**: the digest reads each as a
    // normalized path, whose view throws on one that is not, on the prepare worker, at every start
    // until the file was deleted by hand.
    for (std::uint32_t at = 0; at < names; ++at) {
        if (!Common::takeRun(from, name)) {
            return {};
        }
        const std::string_view text(name.data(), name.size());
        if (!VFS::Path::isNormalized(text) || manifest.intern(text) != at) {
            return {};
        }
    }

    std::uint32_t keys = 0;
    constexpr std::size_t keyBytes = sizeof(ContentStore::Key) + sizeof(std::uint32_t);
    if (!Common::takeValue(from, keys) || keys > from.size() / keyBytes) {
        return {};
    }
    for (std::uint32_t at = 0; at < keys; ++at) {
        StoredKey key;
        std::uint32_t pass = 0;
        if (!Common::takeValue(from, key.mKey.mHash[0]) || !Common::takeValue(from, key.mKey.mHash[1])
            || !Common::takeValue(from, pass) || pass >= sContentPassCount) {
            return {};
        }
        key.mPass = static_cast<ContentPassId>(pass);
        if (manifest.internKey(key) != at) {
            return {};
        }
    }

    std::optional<ContentStore::StampedRecords<Runs>> entries = ContentStore::StampedRecords<Runs>::decode(
        from,
        [&](std::span<const std::byte>& bytesLeft, std::string& model) {
            std::uint32_t index = 0;
            if (!Common::takeValue(bytesLeft, index) || index >= names) {
                return false;
            }
            model = manifest.mNames[index];
            return true;
        },
        [&](std::span<const std::byte>& bytesLeft, Runs& runs) {
            return takeIndices(bytesLeft, names, manifest.mFiles, runs.mFirst, runs.mCount)
                && takeIndices(bytesLeft, keys, manifest.mKeyRuns, runs.mKeysFirst, runs.mKeysCount);
        }
    );
    if (!entries.has_value() || !from.empty()) {
        return {};
    }
    manifest.mEntries = std::move(*entries);
    return manifest;
}

std::uint64_t PreparationManifest::digestOf(
    const std::span<const std::string> files,
    ContentStore::FileStamps& stamps
) {
    return digestOfNames(files, stamps);
}

std::optional<std::uint32_t> PreparationManifest::indexOf(const std::string_view name) const {
    const auto found = mNameIndex.find(name);
    if (found == mNameIndex.end()) {
        return std::nullopt;
    }
    return found->second;
}

std::uint32_t PreparationManifest::intern(const std::string_view name) {
    if (const std::optional<std::uint32_t> found = indexOf(name)) {
        return *found;
    }
    const auto index = static_cast<std::uint32_t>(mNames.size());
    const std::string& kept = mNames.emplace_back(name);
    mNameIndex.emplace(std::string_view(kept), index);
    return index;
}

std::uint32_t PreparationManifest::internKey(const StoredKey& key) {
    const auto [found, added] = mKeyIndex.try_emplace(key.mKey, static_cast<std::uint32_t>(mKeys.size()));
    if (added) {
        mKeys.push_back(key);
    }
    return found->second;
}

std::vector<PreparationManifest::Entry> PreparationManifest::entriesOf(const std::string_view model) const {
    std::vector<Entry> entries;
    for (const ContentStore::StampedRecords<Runs>::Record& filed : mEntries.of(model)) {
        const Runs& runs = filed.mPayload;
        Entry& entry = entries.emplace_back(Entry{ .mDigest = filed.mStamp, .mFiles = {} });
        entry.mFiles.reserve(runs.mCount);
        for (std::uint32_t at = 0; at < runs.mCount; ++at) {
            entry.mFiles.push_back(mNames[mFiles[runs.mFirst + at]]);
        }
        entry.mKeys.reserve(runs.mKeysCount);
        for (std::uint32_t at = 0; at < runs.mKeysCount; ++at) {
            entry.mKeys.push_back(mKeys[mKeyRuns[runs.mKeysFirst + at]]);
        }
    }
    std::ranges::sort(entries, {}, &Entry::mDigest);
    return entries;
}

std::optional<std::uint64_t> PreparationManifest::standingDigest(
    const std::string_view model,
    ContentStore::FileStamps& stamps,
    ContentStore::Store& store
) const {
    for (const ContentStore::StampedRecords<Runs>::Record& filed : mEntries.of(model)) {
        const Runs& runs = filed.mPayload;
        const auto names = std::span(mFiles).subspan(runs.mFirst, runs.mCount)
            | std::views::transform([&](const std::uint32_t at) -> const std::string& { return mNames[at]; });
        if (digestOfNames(names, stamps) != filed.mStamp) {
            continue;
        }
        const std::span<const std::uint32_t> keys = std::span(mKeyRuns).subspan(runs.mKeysFirst, runs.mKeysCount);
        const bool held = std::ranges::all_of(keys, [&](const std::uint32_t at) {
            const StoredKey& key = mKeys[at];
            return store.holds(key.mKey, storeKindOf(key.mPass));
        });
        if (held) {
            return filed.mStamp;
        }
    }
    return std::nullopt;
}

void PreparationManifest::keep(const std::string_view model, const Entry& entry, const std::uint32_t day) {
    // The model's own name among the names, which a file of the entries writes it by.
    intern(model);
    const auto first = static_cast<std::uint32_t>(mFiles.size());
    for (const std::string& file : entry.mFiles) {
        mFiles.push_back(intern(file));
    }
    const auto keysFirst = static_cast<std::uint32_t>(mKeyRuns.size());
    for (const StoredKey& key : entry.mKeys) {
        mKeyRuns.push_back(internKey(key));
    }
    mEntries.file(
        model, entry.mDigest,
        Runs{ .mFirst = first,
            .mCount = static_cast<std::uint32_t>(entry.mFiles.size()),
            .mKeysFirst = keysFirst,
            .mKeysCount = static_cast<std::uint32_t>(entry.mKeys.size()) },
        day
    );
}

void PreparationManifest::name(const std::string_view model, const std::uint64_t digest, const std::uint32_t day) {
    mEntries.name(model, digest, day);
}

void PreparationManifest::dropUnnamed(const std::uint32_t day) {
    mEntries.dropUnnamed(day);
}

ByteBuffer PreparationManifest::serialise(const std::uint64_t signature) {
    // The names the entries use, each once, in the order they are first met: a name an entry
    // filed over or dropped named alone stays behind.
    // And the keys likewise.
    constexpr std::uint32_t unused = 0xffffffffu;
    std::vector<std::uint32_t> written(mNames.size(), unused);
    std::vector<std::uint32_t> order;
    std::vector<std::uint32_t> keyWritten(mKeys.size(), unused);
    std::vector<std::uint32_t> keyOrder;
    const auto use
        = [](std::vector<std::uint32_t>& numbered, std::vector<std::uint32_t>& met, const std::uint32_t index) {
              if (numbered[index] == unused) {
                  numbered[index] = static_cast<std::uint32_t>(met.size());
                  met.push_back(index);
              }
          };
    for (const auto& [model, filed] : mEntries) {
        use(written, order, *indexOf(model));
        for (const ContentStore::StampedRecords<Runs>::Record& one : filed) {
            for (std::uint32_t at = 0; at < one.mPayload.mCount; ++at) {
                use(written, order, mFiles[one.mPayload.mFirst + at]);
            }
            for (std::uint32_t at = 0; at < one.mPayload.mKeysCount; ++at) {
                use(keyWritten, keyOrder, mKeyRuns[one.mPayload.mKeysFirst + at]);
            }
        }
    }

    ByteBuffer bytes;
    ContentStore::RecordFile::begin(bytes, sKind, signature);
    Common::putValue(bytes, static_cast<std::uint32_t>(order.size()));
    for (const std::uint32_t index : order) {
        Common::putRun(bytes, std::span<const char>(mNames[index]));
    }
    Common::putValue(bytes, static_cast<std::uint32_t>(keyOrder.size()));
    for (const std::uint32_t index : keyOrder) {
        Common::putValue(bytes, mKeys[index].mKey.mHash[0]);
        Common::putValue(bytes, mKeys[index].mKey.mHash[1]);
        Common::putValue(bytes, static_cast<std::uint32_t>(mKeys[index].mPass));
    }
    mEntries.encode(
        bytes,
        [&](ByteBuffer& into, const std::string_view model) { Common::putValue(into, written[*indexOf(model)]); },
        [&](ByteBuffer& into, const Runs& runs) {
            Common::putValue(into, runs.mCount);
            for (std::uint32_t at = 0; at < runs.mCount; ++at) {
                Common::putValue(into, written[mFiles[runs.mFirst + at]]);
            }
            Common::putValue(into, runs.mKeysCount);
            for (std::uint32_t at = 0; at < runs.mKeysCount; ++at) {
                Common::putValue(into, keyWritten[mKeyRuns[runs.mKeysFirst + at]]);
            }
        }
    );
    ContentStore::RecordFile::seal(bytes, sKind);
    mEntries.markWritten();
    return bytes;
}
} // namespace Rtx
