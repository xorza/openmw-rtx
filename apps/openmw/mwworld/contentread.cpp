#include "contentread.hpp"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stdexcept>
#include <utility>

#include <components/common/text/lower.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadglob.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/esm3/variant.hpp>
#include <components/esmloader/load.hpp>
#include <components/files/conversion.hpp>
#include <components/files/multidircollection.hpp>
#include <components/files/pathhelpers.hpp>
#include <components/loadinglistener/loadinglistener.hpp>

#include "contentloader.hpp"
#include "esmloader.hpp"
#include "globals.hpp"
#include "store.hpp"

namespace MWWorld {
namespace {
std::vector<std::pair<GlobalVariableName, ESM::Variant>> generateDefaultGlobals() {
    return {
        // vanilla Morrowind does not define dayspassed.
        { Globals::sDaysPassed, ESM::Variant(1) }, // but the addons start counting at 1 :(
        { Globals::sWerewolfClawMult, ESM::Variant(25.f) },
        { Globals::sPCKnownWerewolf, ESM::Variant(0) },
        // following should exist in all versions of MW, but not necessarily in TCs
        { Globals::sGameHour, ESM::Variant(0.f) },
        { Globals::sTimeScale, ESM::Variant(30.f) },
        { Globals::sDay, ESM::Variant(1) },
        { Globals::sMonth, ESM::Variant(1) },
        { Globals::sYear, ESM::Variant(1) },
        { Globals::sPCRace, ESM::Variant(0) },
        { Globals::sPCHasCrimeGold, ESM::Variant(0) },
        { Globals::sPCHasGoldDiscount, ESM::Variant(0) },
        { Globals::sCrimeGoldDiscount, ESM::Variant(0) },
        { Globals::sCrimeGoldTurnIn, ESM::Variant(0) },
        { Globals::sPCHasTurnIn, ESM::Variant(0) },
    };
}

struct GameContentLoader : public ContentLoader {
    void addLoader(std::string&& extension, ContentLoader& loader) { mLoaders.emplace(std::move(extension), &loader); }

    void load(const std::filesystem::path& filepath, std::int32_t& index, Loading::Listener* listener) override {
        const auto it = mLoaders.find(Common::lowerCase(Files::pathToUnicodeString(filepath.extension())));
        if (it != mLoaders.end()) {
            const auto filename = filepath.filename();
            Log(Debug::Info) << "Loading content file " << filename;
            if (listener != nullptr) {
                listener->startItem(Files::pathToUnicodeString(filename), ::EsmLoader::fileProgress);
            }
            it->second->load(filepath, index, listener);
        } else {
            std::string msg("Cannot load file: ");
            msg += Files::pathToUnicodeString(filepath);
            throw std::runtime_error(msg.c_str());
        }
    }

private:
    std::map<std::string, ContentLoader*> mLoaders;
};

struct OMWScriptsLoader : public ContentLoader {
    ESMStore& mStore;

    explicit OMWScriptsLoader(ESMStore& store)
        : mStore(store) {}

    void
    load(const std::filesystem::path& filepath, std::int32_t& /*index*/, Loading::Listener* /*listener*/) override {
        mStore.addOMWScripts(filepath);
    }
};

/// Inserts the globals that not every version of the master file has.
void ensureNeededRecords(ESMStore& store) {
    for (const auto& [name, value] : generateDefaultGlobals()) {
        if (store.get<ESM::Global>().search(ESM::RefId::stringRefId(name.getValue())) == nullptr) {
            ESM::Global record;
            record.mId = ESM::RefId::stringRefId(name.getValue());
            record.mValue = value;
            record.mRecordFlags = 0;
            store.insertStatic(record);
        }
    }
}
} // namespace

void readContent(
    Disk::FileSystem& disk,
    const ContentList& list,
    const VFS::Manager& vfs,
    const std::stop_token& stop,
    Loading::Listener& reports,
    LoadedContent& into
) {
    reports.setStages(
        {
            Loading::Stage{ .mLabel = {}, .mWeight = 6.f },
            Loading::Stage{ .mLabel = {}, .mWeight = list.mGroundcoverFiles.empty() ? 0.f : 1.f },
        }
    );
    reports.startStage();

    into.mFormats.assign(list.mFiles.size(), ESM::GameFormat::Unknown);
    ToUTF8::Utf8Encoder encoder(list.mEncoding);
    ESM::ReadersCache readers(disk);

    GameContentLoader gameContentLoader;
    EsmLoader esmLoader(disk, into.mStore, readers, vfs, &encoder, into.mFormats);

    gameContentLoader.addLoader(".esm", esmLoader);
    gameContentLoader.addLoader(".esp", esmLoader);
    gameContentLoader.addLoader(".omwgame", esmLoader);
    gameContentLoader.addLoader(".omwaddon", esmLoader);
    gameContentLoader.addLoader(".project", esmLoader);

    OMWScriptsLoader omwScriptsLoader(into.mStore);
    gameContentLoader.addLoader(".omwscripts", omwScriptsLoader);

    reports.setItems(list.mFiles.size(), Loading::ItemBar::Shared);

    std::int32_t idx = 0;
    for (const std::string& file : list.mFiles) {
        if (stop.stop_requested()) {
            return;
        }
        const Files::MultiDirCollection& col = list.mFolders.getCollection(Files::getFileExtension(file));
        if (col.doesExist(file)) {
            gameContentLoader.load(col.getPath(file), idx, &reports);
        } else {
            std::string message = "Failed loading " + file + ": the content file does not exist";
            throw std::runtime_error(message);
        }
        idx++;
    }

    if (const auto v = esmLoader.getMasterFileFormat(); v.has_value() && *v == 0) {
        ensureNeededRecords(into.mStore);
    }

    reports.startStage();
    if (!list.mGroundcoverFiles.empty() && !stop.stop_requested()) {
        Log(Debug::Info) << "Loading groundcover:";
        into.mGroundcover.init(
            disk, into.mStore.get<ESM::Static>(), list.mFolders, list.mGroundcoverFiles, list.mEncoding, &reports
        );
    }
}

ContentRead::ContentRead(
    Threads::ThreadSystem& threads,
    Disk::FileSystem& disk,
    ContentList list,
    const VFS::Manager& vfs,
    LoadedContent& into
) {
    mJob.start(
        threads, "content", 1,
        [this, &disk, list = std::move(list), &vfs, &into](const std::stop_token& stop, Threads::Job&) {
            readContent(disk, list, vfs, stop, mReports, into);
        }
    );
}

void ContentRead::finish(Loading::Listener& screen) {
    constexpr std::chrono::milliseconds patience{ 50 };
    while (!mJob.waitFor(patience).isDone()) {
        mReports.update(screen);
        // Keep the window responsive while the reading reports no progress
        screen.increaseProgress(0);
    }
}
} // namespace MWWorld
