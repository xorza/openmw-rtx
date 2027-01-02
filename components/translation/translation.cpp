#include "translation.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#include <components/common/bytes/endianness.hpp>
#include <components/common/language/result.hpp>
#include <components/common/text/algorithm.hpp>
#include <components/disk/entry.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/files/pathhelpers.hpp>
#include <components/platform/wholefile.hpp>

namespace Translation {
namespace {
// Returns an empty string if there is no such file. The files are originally located next to Morrowind.exe, one
// level above the data directory.
std::string readBinaryFile(
    Disk::FileSystem& disk,
    const std::filesystem::path& dataDirectory,
    std::string_view fileName
) {
    for (const std::filesystem::path& directory : { dataDirectory, dataDirectory.parent_path() }) {
        // The directory above may be unreadable, which is not an error
        const Result<std::vector<Disk::Entry>, std::error_code> entries = disk.list(directory);
        if (!entries.isOk()) {
            continue;
        }
        for (const Disk::Entry& entry : entries.value()) {
            std::string data;
            if (Common::ciEqual(Files::pathToUnicodeString(entry.mPath.filename()), fileName)
                && disk.readWhole(entry.mPath, data, Platform::sUnbounded).isOk()) {
                return data;
            }
        }
    }
    return {};
}

std::uint32_t getUint32(std::string_view data, std::size_t offset) {
    std::uint32_t value = 0;
    if (offset > data.size() || data.size() - offset < sizeof(value)) {
        throw std::runtime_error("Unexpected end of a binary translation file");
    }
    std::memcpy(&value, data.data() + offset, sizeof(value));
    return Common::fromLittleEndian(value);
}

std::string_view getString(std::string_view data, std::size_t offset) {
    const std::size_t end = data.find('\0', offset);
    if (end == std::string_view::npos) {
        throw std::runtime_error("Unexpected end of a binary translation file");
    }
    return data.substr(offset, end - offset);
}
} // namespace

Storage::Storage() = default;

void Storage::loadTranslationData(
    Disk::FileSystem& disk,
    const Files::Collections& dataFileCollections,
    std::string_view esmFileName
) {
    std::string_view esmNameNoExtension = Files::stemFile(esmFileName);

    loadData(disk, mCellNamesTranslations, esmNameNoExtension, "cel", dataFileCollections);
    loadData(disk, mPhraseForms, esmNameNoExtension, "top", dataFileCollections);
    loadData(disk, mKeywords, esmNameNoExtension, "mrk", dataFileCollections);

    if (Common::ciEqual(esmFileName, "Morrowind.esm")) {
        loadBinaryData(disk, dataFileCollections);
    }
}

void Storage::loadData(
    Disk::FileSystem& disk,
    ContainerType& container,
    std::string_view fileNameNoExtension,
    std::string_view extension,
    const Files::Collections& dataFileCollections
) {
    std::string fileName(fileNameNoExtension);
    fileName += '.';
    fileName += extension;

    const Files::MultiDirCollection& collection = dataFileCollections.getCollection(extension);
    if (collection.doesExist(fileName)) {
        Result<std::string, Platform::IoError> text = disk.readText(collection.getPath(fileName));
        if (!text.isOk()) {
            throw std::runtime_error("failed to read translation file: " + fileName);
        }
        std::istringstream stream(std::move(text.value()));

        loadDataFromStream(container, stream);
    }
}

void Storage::loadDataFromStream(ContainerType& container, std::istream& stream) {
    std::string line;
    while (!stream.eof() && !stream.fail()) {
        std::getline(stream, line);
        if (!line.empty()) {
            const std::string_view utf8 = mEncoder->getUtf8(line);

            std::size_t tabPos = utf8.find('\t');
            if (tabPos != std::string::npos && tabPos > 0 && tabPos < utf8.size() - 1) {
                const std::string_view key = utf8.substr(0, tabPos);
                const std::string_view value = utf8.substr(tabPos + 1);

                if (!key.empty() && !value.empty()) {
                    container.emplace(key, value);
                }
            }
        }
    }
}

void Storage::loadBinaryData(Disk::FileSystem& disk, const Files::Collections& dataFileCollections) {
    const Files::MultiDirCollection& collection = dataFileCollections.getCollection("esm");
    if (!collection.doesExist("Morrowind.esm")) {
        return;
    }

    const std::filesystem::path dataDirectory = collection.getPath("Morrowind.esm").parent_path();

    if (!dataFileCollections.getCollection("cel").doesExist("Morrowind.cel")) {
        loadBinaryCellNames(readBinaryFile(disk, dataDirectory, "celldata.bin"));
    }
    if (!dataFileCollections.getCollection("top").doesExist("Morrowind.top")) {
        loadBinaryPhraseForms(readBinaryFile(disk, dataDirectory, "topdata.bin"));
    }
}

void Storage::loadBinaryCellNames(std::string_view data) {
    if (data.empty()) {
        return;
    }

    // Number of cells, then offsets of the original and the translated name for each of them
    const std::uint32_t count = getUint32(data, 0);
    for (std::size_t i = 0; i < count; ++i) {
        const std::size_t record = 4 + i * 8;
        std::string name(mEncoder->getUtf8(getString(data, getUint32(data, record))));
        const std::string_view translation = mEncoder->getUtf8(getString(data, getUint32(data, record + 4)));
        if (!name.empty() && !translation.empty()) {
            mCellNamesTranslations.emplace(std::move(name), translation);
        }
    }
}

void Storage::loadBinaryPhraseForms(std::string_view data) {
    if (data.empty()) {
        return;
    }

    // Number and position of topic name offsets, then number and position of phrases. Each phrase is an offset of
    // its text and an index of the topic it leads to.
    const std::uint32_t topicsCount = getUint32(data, 0);
    const std::uint32_t topicsOffset = getUint32(data, 4);
    const std::uint32_t phrasesCount = getUint32(data, 8);
    const std::uint32_t phrasesOffset = getUint32(data, 12);
    for (std::size_t i = 0; i < phrasesCount; ++i) {
        const std::size_t record = phrasesOffset + i * 8;
        std::string phrase(mEncoder->getUtf8(getString(data, getUint32(data, record))));
        // .top files have asterisks in place of the pseudo-asterisks used by the dialogue text
        std::ranges::replace(phrase, '\x7F', '*');

        const std::uint32_t topicIndex = getUint32(data, record + 4);
        if (topicIndex >= topicsCount) {
            throw std::runtime_error("Invalid topic index in a binary translation file");
        }
        const std::size_t topicRecord = topicsOffset + std::size_t{ topicIndex } * 4;
        const std::string_view topic = mEncoder->getUtf8(getString(data, getUint32(data, topicRecord)));

        if (!phrase.empty() && !topic.empty()) {
            mPhraseForms.emplace(std::move(phrase), topic);
        }
    }
}

std::string_view Storage::translateCellName(std::string_view cellName) const {
    auto entry = mCellNamesTranslations.find(cellName);

    if (entry == mCellNamesTranslations.end()) {
        return cellName;
    }

    return entry->second;
}

std::string_view Storage::topicStandardForm(std::string_view phrase) const {
    auto phraseFormsIterator = mPhraseForms.find(phrase);

    if (phraseFormsIterator != mPhraseForms.end()) {
        return phraseFormsIterator->second;
    }
    return phrase;
}

std::string_view Storage::topicKeyword(std::string_view phrase) const {
    auto entry = mKeywords.find(phrase);

    if (entry == mKeywords.end()) {
        return phrase;
    }

    return entry->second;
}

void Storage::addPhraseForm(std::string_view phrase, std::string_view topicId) {
    mPhraseForms.emplace(phrase, topicId);
}

void Storage::setEncoder(ToUTF8::Utf8Encoder* encoder) {
    mEncoder = encoder;
}
} // namespace Translation
