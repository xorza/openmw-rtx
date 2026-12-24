#include "pipelinecache.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <components/crashcatcher/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/misc/result.hpp>
#include <components/platform/folder.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/common/mebibytes.hpp>
#include <components/rtxvulkan/device/bringup/result.hpp>

namespace Rtx
{
    namespace
    {
        /// Bytes of `VkPipelineCacheHeaderVersionOne`, which every blob starts with.
        constexpr std::size_t sHeaderBytes = 32;

        /// Where the fields identifying the writer sit inside that header.
        constexpr std::size_t sVersionAt = 4;
        constexpr std::size_t sVendorAt = 8;
        constexpr std::size_t sDeviceAt = 12;
        constexpr std::size_t sUuidAt = 16;

        /// Why a blob is refused for its size alone, which the read asks before it reads as well.
        constexpr std::string_view sTooShort = "is shorter than a cache header";
        constexpr std::string_view sTooLong = "is larger than a cache is kept";

        /// Vulkan has the driver check its own header and nothing after it, so a short or zeroed body
        /// would reach the driver; this header (length, digest, device, as DXVK and Fossilize write
        /// theirs) lets a run refuse it first. The driver's version is in it as well as the UUID,
        /// because some drivers keep their UUID across an update.
        struct FileHeader
        {
            std::array<char, 8> mMagic;
            std::uint32_t mFormat;
            std::uint32_t mVendor;
            std::uint32_t mDevice;
            std::uint32_t mDriver;
            std::array<std::uint8_t, VK_UUID_SIZE> mUuid;
            std::uint64_t mBlobBytes;
            Misc::DigestWords mBlobDigest;
        };
        static_assert(sizeof(FileHeader) == 64, "the file's header carries no padding");

        constexpr std::array<char, 8> sMagic{ 'O', 'M', 'W', 'R', 'T', 'X', 'P', 'C' };
        constexpr std::uint32_t sFormat = 1;

        Misc::DigestWords digestOf(std::span<const std::byte> blob)
        {
            Misc::HashState digest;
            digest.add(blob);
            return digest.getWords();
        }

        /// The header the file opens with for `blob`, written on the device `properties` names.
        FileHeader headerFor(std::span<const std::byte> blob, const VkPhysicalDeviceProperties& properties)
        {
            FileHeader header{ .mMagic = sMagic,
                .mFormat = sFormat,
                .mVendor = properties.vendorID,
                .mDevice = properties.deviceID,
                .mDriver = properties.driverVersion,
                .mUuid = {},
                .mBlobBytes = blob.size(),
                .mBlobDigest = digestOf(blob) };
            std::memcpy(header.mUuid.data(), properties.pipelineCacheUUID, VK_UUID_SIZE);
            return header;
        }

        /// What every file this renderer keeps in the cache directory is called, before its key.
        constexpr std::string_view sPrefix = "rtx-";
        constexpr std::string_view sSuffix = ".pipelinecache";

        /// How many caches other than this run's are kept, oldest first to go. A bound and not a
        /// purge: sweeping them all made every switch of card or shader tree a cold compile.
        constexpr std::size_t sKeptCaches = 4;

        std::uint32_t readWord(std::span<const std::byte> data, std::size_t at)
        {
            std::uint32_t word = 0;
            std::memcpy(&word, data.data() + at, sizeof(word));
            return word;
        }

        void appendHex(std::string& name, std::span<const std::uint8_t> bytes)
        {
            constexpr std::array<char, 16> digits{ '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'a', 'b', 'c', 'd',
                'e', 'f' };

            for (const std::uint8_t byte : bytes)
            {
                name.push_back(digits[byte >> 4]);
                name.push_back(digits[byte & 0xF]);
            }
        }

        /// The name is the key (driver, shaders), so a run reads only the file it can use and
        /// `sweep` bounds the rest.
        std::filesystem::path cachePath(const PipelineCacheSpec& spec, const VkPhysicalDeviceProperties& properties,
            const Misc::DigestWords& shaders)
        {
            if (spec.mDirectory.empty())
                return {};

            std::error_code failed;
            std::filesystem::create_directories(spec.mDirectory, failed);
            if (failed)
                return {};

            std::array<std::uint8_t, sizeof(shaders)> digest{};
            std::memcpy(digest.data(), shaders.data(), digest.size());

            std::string name(sPrefix);
            appendHex(name, properties.pipelineCacheUUID);
            name.push_back('-');
            appendHex(name, digest);
            name += sSuffix;

            return spec.mDirectory / name;
        }
    }

    Result<void, std::string_view> PipelineCache::accepts(
        std::span<const std::byte> blob, const VkPhysicalDeviceProperties& properties)
    {
        if (blob.size() < sHeaderBytes)
            return Err{ sTooShort };
        if (blob.size() > sMostBytes)
            return Err{ sTooLong };
        if (readWord(blob, 0) != sHeaderBytes || readWord(blob, sVersionAt) != VK_PIPELINE_CACHE_HEADER_VERSION_ONE)
            return Err{ "has no header of the one version Vulkan defines" };
        if (readWord(blob, sVendorAt) != properties.vendorID)
            return Err{ "was written for another vendor's device" };
        if (readWord(blob, sDeviceAt) != properties.deviceID)
            return Err{ "was written for another device" };
        if (std::memcmp(blob.data() + sUuidAt, properties.pipelineCacheUUID, VK_UUID_SIZE) != 0)
            return Err{ "was written by another driver build" };

        return {};
    }

    std::span<const std::byte> PipelineCache::Stored::getBlob() const
    {
        if (mFile.empty())
            return {};
        return std::span(mFile).subspan(sizeof(FileHeader));
    }

    Result<PipelineCache::Stored, std::string_view> PipelineCache::read(
        const std::filesystem::path& path, const VkPhysicalDeviceProperties& properties)
    {
        // Bounded before the body is read: the file refused for its size is the costliest to read.
        Stored stored;
        if (const Result<void, Platform::IoError> read
            = Platform::readWhole(path, stored.mFile, sizeof(FileHeader) + sMostBytes);
            !read.isOk())
        {
            if (read.error().mFailure == Platform::IoFailure::NotFound)
            {
                stored.mFile.clear();
                stored.mDigest = digestOf({});
                return stored;
            }
            if (read.error().mFailure == Platform::IoFailure::TooLarge)
                return Err{ sTooLong };
            return Err{ "could not be read" };
        }
        if (stored.mFile.size() < sizeof(FileHeader))
            return Err{ "is shorter than its own header" };

        FileHeader header{};
        std::memcpy(&header, stored.mFile.data(), sizeof(header));
        if (header.mMagic != sMagic || header.mFormat != sFormat)
            return Err{ "is in no format this renderer writes" };
        if (header.mVendor != properties.vendorID || header.mDevice != properties.deviceID
            || header.mDriver != properties.driverVersion
            || std::memcmp(header.mUuid.data(), properties.pipelineCacheUUID, VK_UUID_SIZE) != 0)
            return Err{ "was written on another device or driver" };
        if (header.mBlobBytes > sMostBytes)
            return Err{ sTooLong };
        if (header.mBlobBytes != stored.mFile.size() - sizeof(FileHeader))
            return Err{ "holds another length than its header says" };

        stored.mDigest = digestOf(stored.getBlob());
        if (stored.mDigest != header.mBlobDigest)
            return Err{ "holds another body than its header says" };

        if (const Result<void, std::string_view> accepted = accepts(stored.getBlob(), properties); !accepted.isOk())
            return Err{ accepted.error() };

        return stored;
    }

    PipelineCache::PipelineCache(VkDevice device, const VkPhysicalDeviceProperties& properties,
        const PipelineCacheSpec& spec, const Misc::DigestWords& shaders)
        : mDevice(device)
        , mProperties(properties)
        , mPath(cachePath(spec, properties, shaders))
    {
        // A player whose driver chokes on the cache reads which file to delete.
        const Crash::NoteScope noted("loading the pipeline cache \"{}\"", Files::pathToUnicodeString(mPath));

        // No file is no object: `PipelineCacheSpec::mDirectory` says why a measuring process may
        // not share even an empty one between its compiles.
        if (mPath.empty())
            return;

        // Nothing here fails loudly: a refused sweep or a read that cannot allocate starts the cache
        // empty. The sweep comes before the read so a run that fails to load its file has still
        // swept.
        Stored loaded{ .mFile = {}, .mDigest = digestOf({}) };
        tearDown("the pipeline cache starts empty", [&] {
            sweep();
            Result<Stored, std::string_view> found = read(mPath, properties);
            if (found.isOk())
                loaded = std::move(found.value());
            else
                Log(Debug::Info) << "Rtx: the pipeline cache starts empty: "
                                 << Files::pathToUnicodeString(mPath.filename()) << ' ' << found.error();
        });
        const std::span<const std::byte> blob = loaded.getBlob();
        mKeptBytes = blob.size();
        mKeptDigest = loaded.mDigest;

        const VkPipelineCacheCreateInfo describe{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .initialDataSize = blob.size(),
            .pInitialData = blob.empty() ? nullptr : blob.data(),
        };

        // Into a local, for the reason `Owned::make` gives.
        VkPipelineCache created = VK_NULL_HANDLE;
        if (vkCreatePipelineCache(device, &describe, nullptr, &created) == VK_SUCCESS)
            mHandle = Immediate<VkPipelineCache, vkDestroyPipelineCache>(device, created);
        else
            Log(Debug::Warning) << "Rtx: no pipeline cache; every shader will be compiled from source";
    }

    PipelineCache::~PipelineCache()
    {
        // Allocating the blob can throw, and a cache that failed to save is not worth taking the
        // process down over.
        tearDown("the pipeline cache was not saved", [&] { save(); });
    }

    void PipelineCache::sweep() const
    {
        if (mPath.empty())
            return;

        const std::filesystem::path::string_type mine = mPath.filename().native();
        const std::filesystem::path::string_type prefix = std::filesystem::path(sPrefix).native();
        const std::filesystem::path::string_type suffix = std::filesystem::path(sSuffix).native();

        std::vector<std::pair<std::filesystem::file_time_type, std::filesystem::path>> others;

        // Listed whole before anything goes, and nothing swept where it could not be listed.
        const std::optional<std::vector<std::filesystem::directory_entry>> listed
            = Platform::listFolder(mPath.parent_path());
        if (!listed.has_value())
            return;

        const std::filesystem::file_time_type now = std::filesystem::file_time_type::clock::now();
        for (const std::filesystem::directory_entry& entry : *listed)
        {
            const std::filesystem::path::string_type name = entry.path().filename().native();
            if (name == mine || !name.starts_with(prefix))
                continue;

            if (Platform::sweepStalePartial(entry, now) != Platform::Partial::None)
                continue;

            if (!name.ends_with(suffix))
                continue;

            std::error_code ignored;
            // A directory somebody named `rtx-something` is not this renderer's to remove, and
            // neither is a link: what is swept is the kind of thing `write` leaves.
            if (!entry.is_regular_file(ignored))
                continue;

            others.emplace_back(entry.last_write_time(ignored), entry.path());
        }

        if (others.size() <= sKeptCaches)
            return;

        // Oldest first, and this run's own is not among them: it is written after this and is the
        // newest there will be, so the bound counts the others.
        std::sort(others.begin(), others.end());
        for (std::size_t at = 0; at < others.size() - sKeptCaches; ++at)
        {
            std::error_code ignored;
            std::filesystem::remove(others[at].second, ignored);
        }
    }

    std::optional<Misc::ByteBuffer> PipelineCache::readBlob(const BlobRead& read)
    {
        Misc::ByteBuffer data;
        for (std::uint32_t tries = 0; tries < sReadTries; ++tries)
        {
            std::size_t bytes = 0;
            if (read(bytes, nullptr) != VK_SUCCESS || bytes == 0)
                return std::nullopt;

            data.resize(bytes);
            const VkResult result = read(bytes, data.data());
            if (result != VK_SUCCESS && result != VK_INCOMPLETE)
                return std::nullopt;
            assert(bytes <= data.size() && "a driver wrote past the bytes it was given");
            data.resize(bytes);
            if (result == VK_SUCCESS)
                break;
        }
        if (data.empty())
            return std::nullopt;
        return data;
    }

    void PipelineCache::save()
    {
        if (mPath.empty() || mHandle.get() == VK_NULL_HANDLE)
            return;

        const std::optional<Misc::ByteBuffer> read = readBlob([&](std::size_t& size, void* const into) {
            return vkGetPipelineCacheData(mDevice, mHandle.get(), &size, into);
        });
        if (!read.has_value())
            return;
        const Misc::ByteBuffer& data = *read;
        const std::size_t bytes = data.size();

        // A run that compiled nothing new writes nothing: rewriting a megabyte to record no change
        // costs more than the cache saves.
        const Misc::DigestWords digest = digestOf(data);
        if (bytes == mKeptBytes && digest == mKeptDigest)
            return;

        // Removed rather than written: the next run would refuse a blob this size, and the smaller
        // file already there would have the run after that grow past the cap again.
        if (bytes > sMostBytes)
        {
            Log(Debug::Warning) << std::format(
                "Rtx: the pipeline cache reached {:.1f} MiB and was dropped rather than kept", mebibytes(bytes));

            std::error_code tooBig;
            std::filesystem::remove(mPath, tooBig);
            return;
        }

        // Written whole and synced: two processes closing at once would interleave in place into a
        // valid header over a mixed body, and a power loss after an unsynced rename can leave the
        // name on a body never written. A killed process's temporary is swept with the old caches.
        const FileHeader header = headerFor(data, mProperties);
        const std::array<std::span<const std::byte>, 2> parts{ std::as_bytes(std::span(&header, 1)),
            std::as_bytes(std::span(data.data(), bytes)) };
        if (Platform::writeWhole(mPath, parts, Platform::Durability::Synced).isOk())
        {
            mKeptBytes = bytes;
            mKeptDigest = digest;
        }
    }
}
