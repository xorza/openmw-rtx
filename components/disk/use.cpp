#include "use.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <components/common/text/conversion.hpp>

#include "filefigures.hpp"
#include "filesystem.hpp"

namespace Disk {
namespace {
FileFigures growthOf(const FileFigures& now, const FileFigures& before) {
    return { .mSize = now.mSize,
        .mOpens = now.mOpens - before.mOpens,
        .mReads = now.mReads - before.mReads,
        .mReadBytes = now.mReadBytes - before.mReadBytes,
        .mDriveBytes = now.mDriveBytes - before.mDriveBytes,
        .mWrittenBytes = now.mWrittenBytes - before.mWrittenBytes,
        .mFailures = now.mFailures - before.mFailures };
}

void add(FileFigures& all, const FileFigures& file) {
    all.mSize += file.mSize;
    all.mOpens += file.mOpens;
    all.mReads += file.mReads;
    all.mReadBytes += file.mReadBytes;
    all.mDriveBytes += file.mDriveBytes;
    all.mWrittenBytes += file.mWrittenBytes;
    all.mFailures += file.mFailures;
}

bool isNothing(const FileFigures& file) {
    return file.mOpens == 0 && file.mReads == 0 && file.mWrittenBytes == 0 && file.mFailures == 0;
}

struct Grown {
    std::size_t mRow = 0;
    FileFigures mFigures;
};

/// The files with more than `over` of `figure`, the most first.
std::vector<FileUse> mostOf(
    std::vector<Grown>& grown,
    std::uint64_t FileFigures::* const figure,
    const std::uint64_t over,
    const FileSystem& disk
) {
    const auto of = [figure](const Grown& file) { return file.mFigures.*figure; };
    const auto end = grown.begin() + static_cast<std::ptrdiff_t>(std::min(DiskUse::sNamedMost, grown.size()));
    std::ranges::partial_sort(grown, end, std::ranges::greater{}, of);
    std::vector<FileUse> most;
    for (auto file = grown.begin(); file != end && of(*file) > over; ++file) {
        most.push_back(
            { .mName = Common::u8StringToString(disk.pathOf(file->mRow).filename().u8string()),
                .mFigures = file->mFigures }
        );
    }
    return most;
}

double megabytesOf(const std::uint64_t bytes) {
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

/// Adds a line of the first `most` of `files` under `heading`, each as `say` says it after its name.
template <class Say>
void addLine(
    std::string& text,
    const std::string_view heading,
    const std::vector<FileUse>& files,
    const std::size_t most,
    const Say& say
) {
    for (std::size_t at = 0; at < std::min(most, files.size()); ++at) {
        text += at == 0 ? std::format("\n{}: ", heading) : "; ";
        std::format_to(std::back_inserter(text), "\"{}\" ", files[at].mName);
        say(text, files[at].mFigures);
    }
}
} // namespace

DiskUse DiskReader::take() {
    std::vector<FileFigures> files;
    const DiskFigures now = mDisk.read(files);

    DiskUse use;
    use.mNotThere = now.mNotThere - mBefore.mNotThere;
    use.mFailures = now.mFailures - mBefore.mFailures;
    use.mOpenNow = now.mOpenNow;
    use.mOpenMost = now.mOpenMost;
    std::vector<Grown> grown;
    for (std::size_t row = 0; row < files.size(); ++row) {
        const FileFigures figures = growthOf(files[row], row < mFilesBefore.size() ? mFilesBefore[row] : FileFigures{});
        if (!isNothing(figures)) {
            add(use.mAll, figures);
            grown.push_back({ .mRow = row, .mFigures = figures });
        }
    }
    use.mFiles = grown.size();
    use.mMostRead = mostOf(grown, &FileFigures::mReadBytes, 0, mDisk);
    use.mOpenedAgain = mostOf(grown, &FileFigures::mOpens, 1, mDisk);
    use.mRefused = mostOf(grown, &FileFigures::mFailures, 0, mDisk);
    mBefore = now;
    mFilesBefore = std::move(files);
    return use;
}

std::string DiskUse::describe(const std::size_t most) const {
    std::string text;
    if (mFiles > 0 || mNotThere > 0) {
        text = std::format(
            "Files: {} opened {} times and read for {:.1f} MB in {} reads, {:.1f} of it from the drive; {:.1f} MB "
            "written; {} asked for and not there; {} open, {} at the most",
            mFiles, mAll.mOpens, megabytesOf(mAll.mReadBytes), mAll.mReads, megabytesOf(mAll.mDriveBytes),
            megabytesOf(mAll.mWrittenBytes), mNotThere, mOpenNow, mOpenMost
        );
    }
    addLine(text, "Read the most", mMostRead, most, [](std::string& into, const FileFigures& file) {
        std::format_to(
            std::back_inserter(into), "{:.1f} MB in {} reads, {:.2f} of its size", megabytesOf(file.mReadBytes),
            file.mReads, file.mSize > 0 ? static_cast<double>(file.mReadBytes) / static_cast<double>(file.mSize) : 0.0
        );
    });
    addLine(text, "Opened again", mOpenedAgain, most, [](std::string& into, const FileFigures& file) {
        std::format_to(std::back_inserter(into), "{} times", file.mOpens);
    });
    addLine(text, "Refused by the disk", mRefused, most, [](std::string& into, const FileFigures& file) {
        std::format_to(std::back_inserter(into), "{} times", file.mFailures);
    });
    return text;
}
} // namespace Disk
