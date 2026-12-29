/*
  OpenMW - The completely unofficial reimplementation of Morrowind
  Copyright (C) 2008-2010  Nicolay Korslund
  Email: < korslund@gmail.com >
  WWW: https://openmw.org/

  This file (bsafile.hpp) is part of the OpenMW package.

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

#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string>
#include <vector>

#include <components/files/constrainedfilestreambuf.hpp>
#include <components/files/conversion.hpp>
#include <components/files/istreamptr.hpp>

namespace Bsa
{

    enum class BsaVersion : std::uint32_t
    {
        Unknown = 0x0,
        Uncompressed = 0x100,
        Compressed = 0x415342, // B, S, A,
        BA2GNRL = 4281155, // used by FO4, BSA which contains files
        BA2DX10 = 4281156 // used by FO4, BSA which contains textures
    };

    /**
       This class is used to read "Bethesda Archive Files", or BSAs.
     */
    class BSAFile
    {
    public:
#pragma pack(push)
#pragma pack(1)
        struct Hash
        {
            std::uint32_t mLow;
            std::uint32_t mHigh;
        };
#pragma pack(pop)

        /// Represents one file entry in the archive
        struct FileStruct
        {
            // File size and offset in file. We store the offset from the
            // beginning of the file, not the offset into the data buffer
            // (which is what is stored in the archive.)
            std::uint32_t mFileSize = 0;
            std::uint64_t mOffset = 0;
            Hash mHash{};
            std::uint32_t mNameOffset = 0;
            std::uint32_t mNameSize = 0;
            std::vector<char>* mNamesBuffer = nullptr;

            std::string_view name() const { return std::string_view(mNamesBuffer->data() + mNameOffset, mNameSize); }
        };
        typedef std::vector<FileStruct> FileList;

    protected:
        bool mHasChanged = false;

        /// True when an archive has been loaded
        bool mIsLoaded = false;

        /// Table of files in this archive
        FileList mFiles;

        /// Filename string buffer
        std::vector<char> mStringBuf;

        /// Used for error messages
        std::filesystem::path mFilepath;

        /// Opened with the archive, and read by position by every entry's stream, which keeps it open past the archive.
        Files::SharedFile mFile;

        /// Error handling
        [[noreturn]] void fail(const std::string& msg) const;

        /// Read header information from the input source
        virtual void readHeader(std::istream& input);
        virtual void writeHeader();

        /// A stream over `size` bytes of the archive from `offset`.
        Files::IStreamPtr openRange(std::uint64_t offset, std::size_t size) const;

    public:
        /* -----------------------------------
         * BSA management methods
         * -----------------------------------
         */

        virtual ~BSAFile() { close(); }
        BSAFile() = default;
        BSAFile(const BSAFile&) = delete;
        BSAFile& operator=(const BSAFile&) = delete;

        /// Open an archive file.
        void open(const std::filesystem::path& file);

        void close();

        /* -----------------------------------
         * Archive file routines
         * -----------------------------------
         */

        /** Open a file contained in the archive.
         * @note Thread safe.
         */
        Files::IStreamPtr getFile(const FileStruct* file);

        /// Adds what `file` holds as the archive's file `filename`. Throws where `file` cannot be read, is longer than
        /// an entry can say, or the archive cannot be written, and the archive then holds what it held.
        void addFile(const std::string& filename, std::istream& file);

        /// Get a list of all files
        /// @note Thread safe.
        const FileList& getList() const { return mFiles; }

        std::string getFilename() const { return Files::pathToUnicodeString(mFilepath); }

        const std::filesystem::path& getPath() const { return mFilepath; }

        // checks version of BSA from file header
        static BsaVersion detectVersion(const std::filesystem::path& filePath);
    };
}
