#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include <benchmark/benchmark.h> // IWYU pragma: keep: the library's one public header

#include <apps/openmw/mwclass/classes.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/contentread.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/ptr.hpp>
#include <components/common/hash/hashstate.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/files/collections.hpp>
#include <components/files/conversion.hpp>
#include <components/files/multidircollection.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/platform/process.hpp>
#include <components/vfs/manager.hpp>

#include "owncontent.hpp"

namespace MWWorld {
namespace {
constexpr const char* sFilesVariable = "OPENMW_CONTENT_BENCH_FILES";

/// The content files a list names, one path a line, in the order they load.
std::vector<std::filesystem::path> readFileList(const char* const path) {
    std::ifstream list(path);
    std::vector<std::filesystem::path> files;
    for (std::string line; std::getline(list, line);) {
        if (!line.empty()) {
            files.push_back(Files::pathFromUnicodeString(line));
        }
    }
    if (files.empty()) {
        throw std::runtime_error(std::format("{}={} names no content file", sFilesVariable, path));
    }
    return files;
}

/// The files as a start reads them, up to where the world is made of them.
struct Content {
    LoadedContent mLoaded;
    ESMStore& mStore = mLoaded.mStore;

    explicit Content(const std::vector<std::filesystem::path>& files) {
        Files::PathContainer folders;
        Disk::FileSystem disk;
        ContentList list{ .mFolders = Files::Collections(disk), .mFiles = {}, .mGroundcoverFiles = {} };
        for (const std::filesystem::path& file : files) {
            folders.push_back(file.parent_path());
            list.mFiles.push_back(Files::pathToUnicodeString(file.filename()));
        }
        list.mFolders = Files::Collections(disk, folders);
        Loading::Listener silent;
        readContent(disk, list, VFS::Manager{}, {}, silent, mLoaded);
        mStore.setUp();
        mStore.validateRecords();
    }

    template <class Visitor>
    void forEachCell(Visitor&& visitor) {
        const Store<ESM::Cell>& cells = mStore.get<ESM::Cell>();
        for (std::size_t i = 0; i < cells.getSize(); ++i) {
            CellStore cell(Cell(*cells.at(i)), mStore);
            cell.load();
            visitor(cell);
        }
    }
};

std::string spell(const HashState& state) {
    return Common::spellHash(state.getWords());
}

/// The files given, and what became of them: every reference that stands, in order, and each name's count, cells and
/// key.
std::string makeLabel(const std::vector<std::filesystem::path>& files) {
    HashState given;
    for (const std::filesystem::path& file : files) {
        const std::string name = Files::pathToUnicodeString(file.filename());
        given.add(std::as_bytes(std::span(name)));
        given.add(static_cast<std::uint64_t>(std::filesystem::file_size(file)));
    }

    Content content(files);
    HashState made;
    const auto addText = [&](const std::string_view text) { made.add(std::as_bytes(std::span(text))); };
    std::set<ESM::RefId> names;
    content.forEachCell([&](CellStore& cell) {
        addText(cell.getCell()->getDescription());
        cell.forEach(
            [&](const Ptr& ptr) {
                const CellRef& reference = ptr.getCellRef();
                const ESM::Position& at = reference.getPosition();
                const std::string name = reference.getRefId().toDebugString();
                names.insert(reference.getRefId());
                addText(
                    std::format(
                        "{} {} {} {} {} {} {} {} {} {} {} {} {} {}", reference.getRefNum().toString(), name,
                        reference.getScale(), at.pos[0], at.pos[1], at.pos[2], at.rot[0], at.rot[1], at.rot[2],
                        reference.getOwner().toDebugString(), reference.getLockLevel(), reference.isLocked(),
                        reference.getKey().toDebugString(), reference.getDestCell().toDebugString()
                    )
                );
                return true;
            },
            true
        );
    });
    for (const ESM::RefId& name : names) {
        addText(std::format("{} {}", name.toDebugString(), content.mStore.getReferences().count(name)));
        for (const ESM::RefId& cell : content.mStore.getReferences().cellsHolding(name)) {
            addText(content.mStore.get<ESM::Cell>().find(cell)->getDescription());
        }
    }
    for (const ESM::Miscellaneous& item : content.mStore.get<ESM::Miscellaneous>()) {
        made.add(item.mData.mFlags & ESM::Miscellaneous::Key);
    }
    return spell(given) + ' ' + spell(made);
}

void registerBenches(const std::vector<std::filesystem::path>& files) {
    const std::string label = makeLabel(files);
    benchmark::RegisterBenchmark("read", [files, label](benchmark::State& state) {
        for ([[maybe_unused]] auto _ : state) {
            const Content content(files);
            benchmark::DoNotOptimize(content.mStore.get<ESM::Cell>().getSize());
        }
        state.SetLabel(label);
    })->Unit(benchmark::kMillisecond);
    const auto content = std::make_shared<Content>(files);
    benchmark::RegisterBenchmark("cells", [content, label](benchmark::State& state) {
        for ([[maybe_unused]] auto _ : state) {
            content->forEachCell([](CellStore& cell) { benchmark::DoNotOptimize(cell.count()); });
        }
        state.SetLabel(label);
    })->Unit(benchmark::kMillisecond);
}
} // namespace
} // namespace MWWorld

int main(std::int32_t argc, char** argv) {
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) {
        return EXIT_FAILURE;
    }
    Platform::Process::keepToPerformanceCores();
    Log::sMinDebugLevel = Debug::Error;
    MWClass::registerClasses();
    try {
        // Before a thread of the bench starts.
        // NOLINTNEXTLINE(concurrency-mt-unsafe): nothing sets a variable here
        const char* const list = std::getenv(MWWorld::sFilesVariable);
        std::optional<MWWorld::OwnContent> own;
        if (list == nullptr || *list == '\0') {
            own.emplace();
        }
        MWWorld::registerBenches(own.has_value() ? std::vector{ own->getFile() } : MWWorld::readFileList(list));
        benchmark::RunSpecifiedBenchmarks();
        benchmark::Shutdown();
    } catch (const std::exception& failure) {
        std::cerr << failure.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
