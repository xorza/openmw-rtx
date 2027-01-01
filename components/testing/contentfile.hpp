#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include <glm/vec2.hpp>

#include <components/esm/refid.hpp>
#include <components/esm3/cellref.hpp>
#include <components/esm3/esmwriter.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/esm3/loadcell.hpp>

namespace TestingOpenMW {
/// A reference as a content file writes it. The content file of its number is counted as the file counts them: 0 is the
/// file itself, 1 the first master it names.
struct ContentReference {
    ESM::CellRef mReference;
    bool mIsDeleted = false;
    ESM::RefId mMovedTo{}; // the cell the file moves it to, empty where it stays
};

struct ContentCell {
    ESM::Cell mCell;
    std::vector<ContentReference> mReferences;
};

ESM::CellRef makeContentReference(std::uint32_t index, std::string_view id, std::int32_t master = 0);

ContentCell makeRoom(const std::string& name, const std::vector<ContentReference>& references = {});

ContentCell makeOutdoors(const glm::ivec2& at, const std::vector<ContentReference>& references = {});

/// A content file of a test's own, written a record at a time and whole once this is gone.
class ContentFile {
public:
    explicit ContentFile(
        const std::filesystem::path& path,
        std::initializer_list<std::string_view> masters = {},
        ESM::FormatVersion version = ESM::DefaultFormatVersion
    );

    ~ContentFile() = default;
    ContentFile(const ContentFile&) = delete;
    ContentFile& operator=(const ContentFile&) = delete;

    void add(const ContentCell& cell);

    template <class Record>
    void add(const Record& record, const bool isDeleted = false) {
        mWriter.startRecord(Record::sRecordId);
        record.save(mWriter, isDeleted);
        mWriter.endRecord(Record::sRecordId);
    }

private:
    std::ofstream mStream;
    ESM::ESMWriter mWriter;
};
} // namespace TestingOpenMW
