#include "sourceindex.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <osg/GL>
#include <osg/Image>

#include <components/contentstore/key.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/rtx/image/texturedata.hpp>
#include <components/rtx/preprocess/passkit/contentbytes.hpp>
#include <components/rtx/preprocess/passkit/filekeys.hpp>
#include <components/rtx/preprocess/texture/filefactspass.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    namespace
    {
        constexpr RecordFileKind sKind{ .mMagic = 0x53585452, .mFormat = 2, .mName = "sources" }; // "RTXS"

        /// What the records were made under: the file key's version and the facts', so whichever moves leaves no
        /// record standing.
        std::uint64_t signatureNow()
        {
            ContentStore::Digest digest(sKind.mName, sKind.mFormat);
            digest.add(sFileKeyVersion);
            digest.add(FileFactsPass::sVersion);
            return digest.getKey().mHash[0];
        }

        void putShape(Misc::ByteBuffer& into, const Resource::HeaderShape& shape)
        {
            ContentBytes::put(into, shape.mWidth);
            ContentBytes::put(into, shape.mHeight);
            ContentBytes::put(into, shape.mDepth);
            ContentBytes::put(into, static_cast<std::int32_t>(shape.mInternalFormat));
            ContentBytes::put(into, static_cast<std::uint32_t>(shape.mPixelFormat));
            ContentBytes::put(into, static_cast<std::uint32_t>(shape.mDataType));
            ContentBytes::put(into, shape.mPacking);
            ContentBytes::put(into, shape.mRowLength);
            ContentBytes::put(into, static_cast<std::uint8_t>(shape.mOrigin));
            ContentBytes::putRun(into, std::span<const osg::Image::MipmapDataType::value_type>(shape.mMipmaps));
        }

        /// **A shape is held to what an image's can be**, as `checkUploadable` holds an image's: sides of a texel at
        /// least, a packing OpenGL has, and its levels' offsets rising, no more of them than its sides halve to. A
        /// header is made of it with no texel to check it against, and every size a reader computes of the header
        /// comes of these.
        bool takeShape(std::span<const std::byte>& from, Resource::HeaderShape& shape)
        {
            std::int32_t internalFormat = 0;
            std::uint32_t pixelFormat = 0;
            std::uint32_t dataType = 0;
            std::uint8_t origin = 0;
            if (!ContentBytes::take(from, shape.mWidth) || !ContentBytes::take(from, shape.mHeight)
                || !ContentBytes::take(from, shape.mDepth) || !ContentBytes::take(from, internalFormat)
                || !ContentBytes::take(from, pixelFormat) || !ContentBytes::take(from, dataType)
                || !ContentBytes::take(from, shape.mPacking) || !ContentBytes::take(from, shape.mRowLength)
                || !ContentBytes::take(from, origin) || !ContentBytes::takeRun(from, shape.mMipmaps))
                return false;
            if (shape.mWidth <= 0 || shape.mHeight <= 0 || shape.mDepth <= 0 || shape.mRowLength < 0
                || origin > static_cast<std::uint8_t>(osg::Image::TOP_LEFT))
                return false;
            if (shape.mPacking != 1 && shape.mPacking != 2 && shape.mPacking != 4 && shape.mPacking != 8)
                return false;
            const std::uint32_t levels
                = levelsTo1x1(static_cast<std::uint32_t>(shape.mWidth), static_cast<std::uint32_t>(shape.mHeight));
            if (shape.mMipmaps.size() >= levels || (!shape.mMipmaps.empty() && shape.mMipmaps.front() == 0)
                || std::ranges::adjacent_find(shape.mMipmaps, std::greater_equal<>{}) != shape.mMipmaps.end())
                return false;
            shape.mInternalFormat = internalFormat;
            shape.mPixelFormat = pixelFormat;
            shape.mDataType = dataType;
            shape.mOrigin = static_cast<osg::Image::Origin>(origin);
            return true;
        }

        /// The bytes `ContentCodec<ImageFacts>` writes, which a record holds as they stand: a byte for whether it
        /// reaches solid, one for its layout and two for its alpha's span, then eight floats, its mean's seven and what
        /// a cut misstates.
        constexpr std::size_t sFactsBytes = 36;

        void putRecord(Misc::ByteBuffer& into, const SourceRecord& record)
        {
            putShape(into, record.mShape);
            ContentBytes::put(into, record.mFacts.mFile.mHash[0]);
            ContentBytes::put(into, record.mFacts.mFile.mHash[1]);
            [[maybe_unused]] const std::size_t before = into.size();
            ContentCodec<ImageFacts>::encode(record.mFacts.mFacts, into);
            assert(into.size() - before == sFactsBytes && "the facts' codec writes another length than a record holds");
        }

        bool takeRecord(std::span<const std::byte>& from, SourceRecord& record)
        {
            if (!takeShape(from, record.mShape) || !ContentBytes::take(from, record.mFacts.mFile.mHash[0])
                || !ContentBytes::take(from, record.mFacts.mFile.mHash[1]) || from.size() < sFactsBytes
                || !ContentCodec<ImageFacts>::decode(from.first(sFactsBytes), record.mFacts.mFacts))
                return false;
            from = from.subspan(sFactsBytes);
            return true;
        }

        /// **A name no path of the game's spells is no index**, as the manifest refuses one.
        bool takePath(std::span<const std::byte>& from, std::string& path)
        {
            std::vector<char> name;
            if (!ContentBytes::takeRun(from, name))
                return false;
            path.assign(name.begin(), name.end());
            return VFS::Path::isNormalized(path);
        }
    }

    SourceIndex::SourceIndex(const std::filesystem::path& path)
    {
        Misc::ByteBuffer bytes;
        std::optional<std::span<const std::byte>> body = RecordFile::read(path, sKind, signatureNow(), bytes);
        if (!body.has_value())
            return;
        std::optional<StampedRecords<SourceRecord>> read
            = StampedRecords<SourceRecord>::decode(*body, takePath, takeRecord);
        if (!read.has_value() || !body->empty())
            return;
        mRecords = std::move(*read);
        mLaidBytes = bytes.size();
    }

    std::optional<SourceRecord> SourceIndex::find(
        const std::string_view path, const std::uint64_t stamp, const std::uint32_t day)
    {
        const std::scoped_lock lock(mMutex);
        const SourceRecord* const found = mRecords.name(path, stamp, day);
        return found != nullptr ? std::optional(*found) : std::nullopt;
    }

    void SourceIndex::file(
        const std::string_view path, const std::uint64_t stamp, const SourceRecord& record, const std::uint32_t day)
    {
        assert(VFS::Path::isNormalized(path) && "a record of a path the game would not spell");
        const std::scoped_lock lock(mMutex);
        mRecords.file(path, stamp, record, day);
    }

    void SourceIndex::dropUnnamed(const std::uint32_t day)
    {
        const std::scoped_lock lock(mMutex);
        mRecords.dropUnnamed(day);
    }

    bool SourceIndex::isChanged() const
    {
        const std::scoped_lock lock(mMutex);
        return mRecords.isChanged();
    }

    Misc::ByteBuffer SourceIndex::serialise()
    {
        Misc::ByteBuffer bytes;
        {
            const std::scoped_lock lock(mMutex);
            bytes.reserve(mLaidBytes + mLaidBytes / 8);
            RecordFile::begin(bytes, sKind, signatureNow());
            mRecords.encode(
                bytes,
                [](Misc::ByteBuffer& into, const std::string_view path) {
                    ContentBytes::putRun(into, std::span<const char>(path));
                },
                putRecord);
            mRecords.markWritten();
            mLaidBytes = bytes.size() + sizeof(ContentStore::Key);
        }
        RecordFile::seal(bytes, sKind);
        return bytes;
    }

    std::size_t SourceIndex::size() const
    {
        const std::scoped_lock lock(mMutex);
        return mRecords.size();
    }
}
