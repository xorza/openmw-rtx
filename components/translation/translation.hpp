#pragma once

#include <components/files/collections.hpp>
#include <components/toutf8/toutf8.hpp>

namespace Disk {
class FileSystem;
}

namespace Translation {
class Storage {
public:
    Storage();

    void loadTranslationData(
        Disk::FileSystem& disk,
        const Files::Collections& dataFileCollections,
        std::string_view esmFileName
    );

    std::string_view translateCellName(std::string_view cellName) const;

    // Standard form usually means nominative case
    std::string_view topicStandardForm(std::string_view phrase) const;

    // The phrase that will act as the hyperlink for the given topic ID
    std::string_view topicKeyword(std::string_view phrase) const;

    // Manual population for testing
    void addPhraseForm(std::string_view phrase, std::string_view topicId);

    void setEncoder(ToUTF8::Utf8Encoder* encoder);

private:
    using ContainerType = std::map<std::string, std::string, std::less<>>;

    void loadData(
        Disk::FileSystem& disk,
        ContainerType& container,
        std::string_view fileNameNoExtension,
        std::string_view extension,
        const Files::Collections& dataFileCollections
    );

    void loadDataFromStream(ContainerType& container, std::istream& stream);

    // The first Russian release of Morrowind comes with celldata.bin and topdata.bin instead of .cel and .top files
    void loadBinaryData(Disk::FileSystem& disk, const Files::Collections& dataFileCollections);

    void loadBinaryCellNames(std::string_view data);

    void loadBinaryPhraseForms(std::string_view data);

    ToUTF8::Utf8Encoder* mEncoder = nullptr;
    ContainerType mCellNamesTranslations, mKeywords, mPhraseForms;
};
} // namespace Translation
