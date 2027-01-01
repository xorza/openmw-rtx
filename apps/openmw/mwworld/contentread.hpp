#pragma once

#include <stop_token>
#include <string>
#include <vector>

#include <components/esm/gameformat.hpp>
#include <components/files/collections.hpp>
#include <components/loadinglistener/asynclistener.hpp>
#include <components/threads/job.hpp>
#include <components/toutf8/toutf8.hpp>

#include "esmstore.hpp"
#include "groundcoverstore.hpp"

namespace Disk {
class FileSystem;
}

namespace Threads {
class ThreadSystem;
}

namespace VFS {
class Manager;
}

namespace MWWorld {
/// What a game is read from.
struct ContentList {
    /// A copy of its own: it lists a folder on the first ask, under no lock.
    Files::Collections mFolders;

    /// By name, in the order they load.
    std::vector<std::string> mFiles;

    /// Empty where no grass is shown.
    std::vector<std::string> mGroundcoverFiles;

    ToUTF8::FromType mEncoding = ToUTF8::WINDOWS_1252;
};

/// What the content files come to, with no world and no game behind it.
struct LoadedContent {
    ESMStore mStore;
    GroundcoverStore mGroundcover;

    /// One for each of `ContentList::mFiles`.
    std::vector<ESM::GameFormat> mFormats;
};

/// Reads the files in their order, up to the one at hand when `stop` is asked. Throws for one that is missing or
/// broken.
void readContent(
    Disk::FileSystem& disk,
    const ContentList& list,
    const VFS::Manager& vfs,
    const std::stop_token& stop,
    Loading::Listener& reports,
    LoadedContent& into
);

/// `readContent` on a thread of its own, from before there is a screen to show it on. Stops after the file at hand when
/// this goes.
class ContentRead {
public:
    /// `into` is the thread's alone until `finish` returns.
    ContentRead(
        Threads::ThreadSystem& threads,
        Disk::FileSystem& disk,
        ContentList list,
        const VFS::Manager& vfs,
        LoadedContent& into
    );

    ~ContentRead() = default;
    ContentRead(const ContentRead&) = delete;
    ContentRead& operator=(const ContentRead&) = delete;

    /// Shows the reading on `screen` until it ends, and throws what it threw.
    void finish(Loading::Listener& screen);

private:
    /// What is reported last is dropped, so the reading opens no load of its own: its end could be lost.
    Loading::AsyncListener mReports;
    Threads::Job mJob;
};
} // namespace MWWorld
