/*
  OpenMW - The completely unofficial reimplementation of Morrowind
  Copyright (C) 2008-2010  Nicolay Korslund
  Email: < korslund@gmail.com >
  WWW: https://openmw.org/

  This file (bsafile.cpp) is part of the OpenMW package.

  OpenMW is distributed as free software: you can redistribute it
  and/or modify it under the terms of the GNU General Public License
  version 3, as published by the Free Software Foundation.

  This program is distributed in the hope that it will be useful, but
  WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
  General Public License for more details.

  You should have received a copy of the GNU General Public License
  version 3 along with this program. If not, see
  https://www.gnu.org/licenses/ .

 */

#include "bsafile.hpp"

#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <istream>
#include <limits>
#include <span>
#include <system_error>
#include <utility>

#include <components/common/language/result.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/fourcc.hpp>
#include <components/files/constrainedfilestream.hpp>
#include <components/files/utils.hpp>
#include <components/platform/wholefile.hpp>

using namespace Bsa;

/// Error handling
[[noreturn]] void BSAFile::fail(const std::string& msg) const {
    throw std::runtime_error("BSA Error: " + msg + "\nArchive: " + Files::pathToUnicodeString(mFilepath));
}

namespace {
// the getHash code is from bsapack from ghostwheel
// the code is also the same as in
// https://github.com/arviceblot/bsatool_rs/commit/67cb59ec3aaeedc0849222ea387f031c33e48c81
BSAFile::Hash getHash(const std::string& name) {
    BSAFile::Hash hash{};
    std::uint32_t l = (static_cast<std::uint32_t>(name.size()) >> 1);
    std::uint32_t sum = 0, off = 0, temp = 0, i = 0, n = 0;

    for (sum = off = i = 0; i < l; i++) {
        sum ^= (static_cast<std::uint32_t>(static_cast<std::int8_t>(name[i])) << (off & 0x1F));
        off += 8;
    }
    hash.mLow = sum;

    for (sum = off = 0; i < name.size(); i++) {
        temp = (static_cast<std::uint32_t>(static_cast<std::int8_t>(name[i])) << (off & 0x1F));
        sum ^= temp;
        n = temp & 0x1F;
        sum = std::rotr(sum, static_cast<std::int32_t>(n)); // binary "rotate right"
        off += 8;
    }
    hash.mHigh = sum;
    return hash;
}
} // namespace

/// Read header information from the input source
void BSAFile::readHeader(std::istream& input) {
    /*
     * The layout of a BSA archive is as follows:
     *
     * - 12 bytes header, contains 3 ints:
     *         id number - equal to 0x100
     *         dirsize - size of the directory block (see below)
     *         numfiles - number of files
     *
     * ---------- start of directory block -----------
     *
     * - 8 bytes*numfiles, each record contains:
     *         fileSize
     *         offset into data buffer (see below)
     *
     * - 4 bytes*numfiles, each record is an offset into the following name buffer
     *
     * - name buffer, indexed by the previous table, each string is
     *   null-terminated. Size is (dirsize - 12*numfiles).
     *
     * ---------- end of directory block -------------
     *
     * - 8*filenum - hash table block, we currently ignore this
     *
     * ----------- start of data buffer --------------
     *
     * - The rest of the archive is file data, indexed by the
     *   offsets in the directory block. The offsets start at 0 at
     *   the beginning of this buffer.
     *
     */
    assert(!mIsLoaded);

    // Total archive size
    const std::streamsize fsize = Files::getStreamSizeLeft(input);

    if (fsize < 12) {
        fail("File too small to be a valid BSA archive");
    }

    // Get essential header numbers
    std::streamsize dirsize = 0;
    std::streamsize filenum = 0;
    {
        // First 12 bytes
        std::uint32_t head[3];

        input.read(reinterpret_cast<char*>(head), 12);

        if (input.fail()) {
            fail(std::format("Failed to read head: {}", std::generic_category().message(errno)));
        }

        if (head[0] != 0x100) {
            fail("Unrecognized BSA header");
        }

        // Total number of bytes used in size/offset-table + filename
        // sections.
        dirsize = head[1];

        // Number of files
        filenum = head[2];
    }

    // Each file must take up at least 21 bytes of data in the bsa. So
    // if files*21 overflows the file size then we are guaranteed that
    // the archive is corrupt.
    if (filenum * 21 > fsize - 12 || dirsize + 8 * filenum > fsize - 12) {
        fail("Directory information larger than entire archive");
    }

    // Read the offset info into a temporary buffer
    std::vector<std::uint32_t> offsets(static_cast<std::size_t>(3 * filenum));
    input.read(reinterpret_cast<char*>(offsets.data()), 12 * filenum);

    if (input.fail()) {
        fail(std::format("Failed to read offsets: {}", std::generic_category().message(errno)));
    }

    // Read the string table
    mStringBuf.resize(static_cast<std::size_t>(dirsize - 12 * filenum));
    input.read(mStringBuf.data(), static_cast<std::streamsize>(mStringBuf.size()));

    if (input.fail()) {
        fail(std::format("Failed to read string table: {}", std::generic_category().message(errno)));
    }

    // Check our position
    assert(input.tellg() == std::streampos(12 + dirsize));
    std::vector<Hash> hashes(static_cast<std::size_t>(filenum));
    static_assert(sizeof(Hash) == 8);
    input.read(reinterpret_cast<char*>(hashes.data()), 8 * filenum);

    if (input.fail()) {
        fail(std::format("Failed to read hashes: {}", std::generic_category().message(errno)));
    }

    // Calculate the offset of the data buffer. All file offsets are
    // relative to this. 12 header bytes + directory + hash table
    // (skipped)
    const std::streamsize fileDataOffset = 12 + dirsize + 8 * filenum;

    // Set up the the FileStruct table
    mFiles.reserve(static_cast<std::size_t>(filenum));
    std::size_t endOfNameBuffer = 0;
    for (std::streamsize i = 0; i < filenum; i++) {
        const std::uint32_t fileSize = offsets[static_cast<std::size_t>(i * 2)];
        const std::streamsize offset
            = static_cast<std::streamsize>(offsets[static_cast<std::size_t>(i * 2 + 1)]) + fileDataOffset;

        if (fileSize + offset > fsize) {
            fail(std::format("Archive contains offsets outside itself: {} + {} > {}", fileSize, offset, fsize));
        }

        if (std::cmp_greater(offset, std::numeric_limits<std::uint32_t>::max())) {
            fail(
                std::format(
                    "Absolute file {} offset is too large: {} > {}", i, offset,
                    std::numeric_limits<std::uint32_t>::max()
                )
            );
        }

        const std::uint32_t nameOffset = offsets[static_cast<std::size_t>(2 * filenum + i)];

        if (nameOffset >= mStringBuf.size()) {
            fail("Archive contains names offset outside itself");
        }

        const char* const begin = mStringBuf.data() + nameOffset;
        const char* const end = reinterpret_cast<const char*>(std::memchr(begin, '\0', mStringBuf.size() - nameOffset));

        if (end == nullptr) {
            fail("Archive contains non-zero terminated string");
        }

        const auto nameSize = static_cast<std::size_t>(end - begin);

        FileStruct fs;

        fs.mFileSize = fileSize;
        fs.mOffset = static_cast<std::uint32_t>(offset);
        fs.mHash = hashes[static_cast<std::size_t>(i)];
        fs.mNameOffset = nameOffset;
        fs.mNameSize = static_cast<std::uint32_t>(nameSize);
        fs.mNamesBuffer = &mStringBuf;

        mFiles.push_back(fs);

        endOfNameBuffer = std::max(endOfNameBuffer, nameOffset + nameSize + 1);
        assert(endOfNameBuffer <= mStringBuf.size());
    }
    mStringBuf.resize(endOfNameBuffer);

    std::ranges::sort(mFiles, [](const FileStruct& left, const FileStruct& right) {
        return left.mOffset < right.mOffset;
    });
}

// What writes an archive does so in place, which no program of the tree asks for and the tests alone do: the file
// system writes a file whole or at its end.
// NOLINTBEGIN(custom-file-outside-the-system)
/// Write header information to the output sink
void Bsa::BSAFile::writeHeader() {
    std::fstream output(mFilepath, std::ios::binary | std::ios::in | std::ios::out);

    std::uint32_t head[3];
    head[0] = 0x100;
    std::uint64_t fileDataOffset = mFiles.empty() ? 12 : mFiles.front().mOffset;
    head[1] = static_cast<std::uint32_t>(fileDataOffset - 12 - 8 * mFiles.size());

    output.seekp(0, std::ios_base::end);

    head[2] = static_cast<std::uint32_t>(mFiles.size());
    output.seekp(0);
    output.write(reinterpret_cast<char*>(head), 12);

    std::ranges::sort(mFiles, [](const FileStruct& left, const FileStruct& right) {
        return std::make_pair(left.mHash.mLow, left.mHash.mHigh) < std::make_pair(right.mHash.mLow, right.mHash.mHigh);
    });

    std::size_t filenum = mFiles.size();
    std::vector<std::uint32_t> offsets(3 * filenum);
    std::vector<Hash> hashes(filenum);
    for (std::size_t i = 0; i < filenum; i++) {
        auto& f = mFiles[i];
        offsets[i * 2] = f.mFileSize;
        offsets[i * 2 + 1] = static_cast<std::uint32_t>(f.mOffset - fileDataOffset);
        offsets[2 * filenum + i] = f.mNameOffset;
        hashes[i] = f.mHash;
    }
    output.write(
        reinterpret_cast<char*>(offsets.data()), static_cast<std::streamsize>(sizeof(std::uint32_t) * offsets.size())
    );
    output.write(reinterpret_cast<char*>(mStringBuf.data()), static_cast<std::streamsize>(mStringBuf.size()));
    output.seekp(static_cast<std::streamoff>(fileDataOffset - 8 * mFiles.size()), std::ios_base::beg);
    output.write(reinterpret_cast<char*>(hashes.data()), static_cast<std::streamsize>(sizeof(Hash) * hashes.size()));
}

// NOLINTEND(custom-file-outside-the-system)

/// Open an archive file.
void BSAFile::open(Disk::FileSystem& disk, const std::filesystem::path& file) {
    if (mIsLoaded) {
        close();
    }

    mFilepath = file;
    const bool stood = disk.exists(file);
    if (!stood) {
        if (const Result<void, Platform::IoError> made = disk.writeWhole(file, "", Platform::Durability::Whole);
            !made.isOk()) {
            fail("Unable to make the archive: " + made.error().mCode.message());
        }
        writeHeader();
    }
    mFile = Files::openSharedFile(disk, mFilepath);
    if (stood) {
        readHeader(*Files::openConstrainedFileStream(mFile));
    }
    mIsLoaded = true;
}

/// Close the archive, write the updated headers to the file
void Bsa::BSAFile::close() {
    if (mHasChanged) {
        writeHeader();
    }

    mFiles.clear();
    mStringBuf.clear();
    mFile.reset();
    mIsLoaded = false;
}

Files::IStreamPtr Bsa::BSAFile::getFile(const FileStruct* file) {
    return openRange(file->mOffset, file->mFileSize);
}

Files::IStreamPtr Bsa::BSAFile::openRange(std::uint64_t offset, std::size_t size) const {
    assert(mFile != nullptr);
    return Files::openConstrainedFileStream(mFile, offset, size);
}

// NOLINTBEGIN(custom-file-outside-the-system): in place, as `writeHeader`.
void Bsa::BSAFile::addFile(const std::string& filename, std::istream& file) {
    if (!mIsLoaded) {
        fail("Unable to add file " + filename + " the archive is not opened");
    }

    file.seekg(0, std::ios::end);
    const std::streamoff size = file.tellg();
    if (size < 0) {
        fail("Unable to add file " + filename + ": it cannot be read");
    }
    if (std::cmp_greater(size, std::numeric_limits<std::uint32_t>::max())) {
        fail("Unable to add file " + filename + ": it is longer than an entry can say");
    }
    file.seekg(0, std::ios::beg);

    // Every entry's place is settled before a byte is written: the ones the longer header will cover move past the end,
    // and the new one follows them.
    const std::uint64_t archiveSize = std::filesystem::file_size(mFilepath);
    const std::uint64_t dataStart = 12 + (12 + 8) * (mFiles.size() + 1) + mStringBuf.size() + filename.size() + 1;
    FileList files = mFiles;
    std::uint64_t end = std::max(archiveSize, dataStart);
    std::ptrdiff_t moved = 0;
    for (FileStruct& entry : files) {
        if (entry.mOffset >= dataStart) {
            break;
        }
        entry.mOffset = end;
        end += entry.mFileSize;
        ++moved;
    }
    // ensure sort order is preserved
    std::ranges::rotate(files, files.begin() + moved);
    if (end > std::numeric_limits<std::uint32_t>::max()) {
        fail("Unable to add file " + filename + ": the archive is too long for another");
    }

    if (archiveSize < dataStart) {
        std::filesystem::resize_file(mFilepath, dataStart);
    }

    std::fstream stream(mFilepath, std::ios::binary | std::ios::in | std::ios::out);
    std::vector<char> buffer;
    for (const FileStruct& entry : std::span(mFiles).first(static_cast<std::size_t>(moved))) {
        buffer.resize(entry.mFileSize);
        stream.seekg(static_cast<std::streamoff>(entry.mOffset), std::ios::beg);
        stream.read(buffer.data(), entry.mFileSize);
        stream.seekp(0, std::ios::end);
        stream.write(buffer.data(), entry.mFileSize);
    }
    stream.seekp(0, std::ios::end);
    if (size > 0) {
        stream << file.rdbuf();
    }
    stream.close();
    // The size, as a copy between streams that ends early is no failure to either. All was written past the old end, so
    // the old length undoes it.
    if (!stream || std::cmp_not_equal(std::filesystem::file_size(mFilepath), end + static_cast<std::uint64_t>(size))) {
        std::error_code ignored;
        std::filesystem::resize_file(mFilepath, archiveSize, ignored);
        fail("Unable to add file " + filename + ": not all of it could be written to the archive");
    }

    FileStruct newFile;
    newFile.mFileSize = static_cast<std::uint32_t>(size);
    newFile.mOffset = end;
    newFile.mHash = getHash(filename);
    newFile.mNameOffset = static_cast<std::uint32_t>(mStringBuf.size());
    newFile.mNameSize = static_cast<std::uint32_t>(filename.size());
    newFile.mNamesBuffer = &mStringBuf;

    mStringBuf.insert(mStringBuf.end(), filename.begin(), filename.end());
    mStringBuf.push_back('\0');

    files.push_back(newFile);
    mFiles = std::move(files);

    mHasChanged = true;
}

// NOLINTEND(custom-file-outside-the-system)

BsaVersion Bsa::BSAFile::detectVersion(Disk::FileSystem& disk, const std::filesystem::path& filePath) {
    const Result<Disk::File, std::error_code> file = disk.open(filePath);
    if (!file.isOk()) {
        return BsaVersion::Unknown;
    }

    // Get essential header numbers

    // First 12 bytes
    std::array<std::uint32_t, 3> head{};
    const Result<std::size_t, std::error_code> got = file.value().readAt(0, std::as_writable_bytes(std::span(head)));
    if (!got.isOk() || got.value() != sizeof(head)) {
        return BsaVersion::Unknown;
    }

    if (head[0] == static_cast<std::uint32_t>(BsaVersion::Uncompressed)) {
        return BsaVersion::Uncompressed;
    }

    if (head[0] == static_cast<std::uint32_t>(BsaVersion::Compressed)) {
        return BsaVersion::Compressed;
    }

    if (head[0] == ESM::fourCC("BTDX")) {
        if (head[2] == ESM::fourCC("GNRL")) {
            return BsaVersion::BA2GNRL;
        }
        if (head[2] == ESM::fourCC("DX10")) {
            return BsaVersion::BA2DX10;
        }
    }

    return BsaVersion::Unknown;
}
