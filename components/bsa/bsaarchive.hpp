#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <stdexcept>

#include <components/common/language/result.hpp>
#include <components/disk/filesystem.hpp>
#include <components/toutf8/toutf8.hpp>
#include <components/vfs/archive.hpp>
#include <components/vfs/file.hpp>
#include <components/vfs/pathutil.hpp>

#include "ba2dx10file.hpp"
#include "ba2gnrlfile.hpp"
#include "bsafile.hpp"
#include "compressedbsafile.hpp"

namespace Bsa {
template <typename BSAFileType>
class BsaArchive;

template <typename FileType>
class BsaArchiveFile : public VFS::File {
public:
    BsaArchiveFile(const Bsa::BSAFile::FileStruct* info, const BsaArchive<FileType>* bsa)
        : mInfo(info)
        , mFile(bsa) {}

    Files::IStreamPtr open() override { return mFile->getFile()->getFile(mInfo); }

    std::filesystem::file_time_type getLastModified() const override {
        const std::filesystem::path& path = mFile->getFile()->getPath();
        const Result<Platform::FileStat, std::error_code> archive = mFile->getDisk().stat(path);
        if (!archive.isOk()) {
            throw std::filesystem::filesystem_error("an archive's time could not be asked", path, archive.error());
        }
        return archive.value().mModified;
    }

    Result<VFS::FileStat, std::error_code> getStat() const override {
        const Result<Platform::FileStat, std::error_code> archive = mFile->getDisk().stat(mFile->getFile()->getPath());
        if (!archive.isOk()) {
            return Err{ archive.error() };
        }
        return VFS::FileStat{
            .mFile = archive.value(), .mEntryOffset = mInfo->mOffset, .mEntrySize = mInfo->mFileSize
        };
    }

    std::string getStem() const override {
        std::string_view name = mInfo->name();
        auto index = name.find_last_of("\\/");
        if (index != std::string_view::npos) {
            name = name.substr(index + 1);
        }
        index = name.find_last_of('.');
        if (index != std::string_view::npos && index != 0) {
            name = name.substr(0, index);
        }
        std::string out;
        std::string_view utf8 = mFile->getUtf8(name, out);
        if (out.data() == utf8.data()) {
            out.resize(utf8.size());
        } else {
            out = utf8;
        }
        return out;
    }

    const Bsa::BSAFile::FileStruct* mInfo;
    const BsaArchive<FileType>* mFile;
};

template <typename BSAFileType>
class BsaArchive : public VFS::Archive {
public:
    BsaArchive(
        Disk::FileSystem& disk,
        const std::filesystem::path& filename,
        const ToUTF8::StatelessUtf8Encoder* encoder
    )
        : VFS::Archive()
        , mDisk(disk)
        , mEncoder(encoder) {
        mFile = std::make_unique<BSAFileType>();
        mFile->open(mDisk, filename);

        std::string buffer;
        for (const Bsa::BSAFile::FileStruct& file : mFile->getList()) {
            mResources.emplace_back(&file, this);
            mFiles.emplace_back(getUtf8(file.name(), buffer));
        }

        std::ranges::sort(mFiles, std::less<>{});
    }

    void listResources(VFS::FileMap& out) override {
        std::string buffer;
        for (auto& resource : mResources) {
            std::string_view path = getUtf8(resource.mInfo->name(), buffer);
            out[VFS::Path::Normalized(path)] = &resource;
        }
    }

    bool contains(VFS::Path::NormalizedView file) const override {
        return std::ranges::binary_search(mFiles, file, std::less<>{});
    }

    std::string getDescription() const override { return std::string{ "BSA: " } + mFile->getFilename(); }

    Disk::FileSystem& getDisk() const { return mDisk; }

    BSAFileType* getFile() const { return mFile.get(); }

    std::string_view getUtf8(std::string_view input, std::string& buffer) const {
        if (mEncoder == nullptr) {
            return input;
        }
        return mEncoder->getUtf8(input, ToUTF8::BufferAllocationPolicy::UseGrowFactor, buffer);
    }

private:
    Disk::FileSystem& mDisk;
    std::unique_ptr<BSAFileType> mFile;
    std::vector<BsaArchiveFile<BSAFileType>> mResources;
    std::vector<VFS::Path::Normalized> mFiles;
    const ToUTF8::StatelessUtf8Encoder* mEncoder;
};

inline std::unique_ptr<VFS::Archive> makeBsaArchive(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    const ToUTF8::StatelessUtf8Encoder* encoder
) {
    switch (Bsa::BSAFile::detectVersion(disk, path)) {
        case Bsa::BsaVersion::Unknown:
            break;
        case Bsa::BsaVersion::Uncompressed:
            return std::make_unique<BsaArchive<Bsa::BSAFile>>(disk, path, encoder);
        case Bsa::BsaVersion::Compressed:
            return std::make_unique<BsaArchive<Bsa::CompressedBSAFile>>(disk, path, encoder);
        case Bsa::BsaVersion::BA2GNRL:
            return std::make_unique<BsaArchive<Bsa::BA2GNRLFile>>(disk, path, encoder);
        case Bsa::BsaVersion::BA2DX10:
            return std::make_unique<BsaArchive<Bsa::BA2DX10File>>(disk, path, encoder);
    }

    throw std::runtime_error("Unknown archive type '" + Files::pathToUnicodeString(path) + "'");
}
} // namespace Bsa
