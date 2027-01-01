#include <cstddef>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <apps/openmw/mwworld/contentread.hpp>
#include <apps/openmw/mwworld/store.hpp>
#include <components/disk/filesystem.hpp>
#include <components/esm/gameformat.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/formatversion.hpp>
#include <components/esm3/loadglob.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/files/collections.hpp>
#include <components/files/multidircollection.hpp>
#include <components/loadinglistener/loadinglistener.hpp>
#include <components/testing/contentfile.hpp>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>
#include <components/vfs/manager.hpp>

namespace MWWorld {
namespace {
/// Writes down the files it hears of, and asks for a stop at one of them.
struct Reports final : Loading::Listener {
    std::vector<std::string> mFiles;
    std::string mStopAt;
    std::stop_source mStop;

    void startItem(const std::string_view name, std::size_t /*range*/) override {
        mFiles.emplace_back(name);
        if (name == mStopAt) {
            mStop.request_stop();
        }
    }
};

ESM::Static makeStatic(const std::string_view id, const std::string_view model) {
    ESM::Static record;
    record.blank();
    record.mId = ESM::RefId::stringRefId(id);
    record.mModel = std::string(model);
    return record;
}

class ContentReadTest : public ::testing::Test {
protected:
    ContentReadTest() {
        write("base.esm", "chair", "base.nif", ESM::DefaultFormatVersion);
        write("first.esp", "chair", "first.nif", ESM::DefaultFormatVersion);
        write("second.omwaddon", "table", "second.nif", ESM::CurrentContentFormatVersion);
        write("new.omwgame", "chair", "new.nif", ESM::CurrentContentFormatVersion);
        write("grass.esp", "fern", "grass/fern.nif", ESM::DefaultFormatVersion);
        std::ofstream(mFolder / "broken.esp") << "TES3, and no more";
        std::ofstream(mFolder / "notes.txt") << "no content";
    }

    void write(
        const std::string_view file,
        const std::string_view id,
        const std::string_view model,
        const ESM::FormatVersion version
    ) const {
        TestingOpenMW::ContentFile(mFolder / file, {}, version).add(makeStatic(id, model));
    }

    ContentList list(const std::vector<std::string>& files, const std::vector<std::string>& grass = {}) const {
        return ContentList{ .mFolders = Files::Collections(mDisk, Files::PathContainer{ mFolder }),
            .mFiles = files,
            .mGroundcoverFiles = grass };
    }

    void read(const std::vector<std::string>& files, const std::vector<std::string>& grass = {}) {
        readContent(mDisk, list(files, grass), mVFS, mReports.mStop.get_token(), mReports, mContent);
    }

    std::string modelOf(const std::string_view id) const {
        const ESM::Static* const record = mContent.mStore.get<ESM::Static>().search(ESM::RefId::stringRefId(id));
        return record == nullptr ? std::string() : std::string(record->mModel.getNormalized().value());
    }

    bool hasDefaultGlobals() const {
        return mContent.mStore.get<ESM::Global>().search(ESM::RefId::stringRefId("gamehour")) != nullptr;
    }

    mutable Disk::FileSystem mDisk;
    std::filesystem::path mFolder = TestingOpenMW::currentTestDirPath();
    VFS::Manager mVFS;
    Reports mReports;
    LoadedContent mContent;
};

TEST_F(ContentReadTest, theLaterFileWinsAndTheGrassComesLast) {
    read({ "base.esm", "first.esp", "second.omwaddon" }, { "grass.esp" });

    EXPECT_EQ(mReports.mFiles, (std::vector<std::string>{ "base.esm", "first.esp", "second.omwaddon", "grass.esp" }));
    EXPECT_EQ(modelOf("chair"), "first.nif");
    EXPECT_EQ(modelOf("table"), "second.nif");
    EXPECT_EQ(modelOf("fern"), "") << "a plant is the grass's alone";
    EXPECT_EQ(
        mContent.mGroundcover.getGroundcoverModel(ESM::RefId::stringRefId("fern")).value(), "meshes/grass/fern.nif"
    );
    EXPECT_EQ(mContent.mFormats, std::vector<ESM::GameFormat>(3, ESM::GameFormat::TES3));
    EXPECT_TRUE(hasDefaultGlobals()) << "the first master is of the original game";
}

TEST_F(ContentReadTest, aMasterOfThisEnginesOwnStatesItsGlobalsItself) {
    read({ "new.omwgame", "base.esm" });
    EXPECT_FALSE(hasDefaultGlobals());
}

TEST_F(ContentReadTest, aStopLeavesTheFilesAfterTheOneAtHand) {
    mReports.mStopAt = "first.esp";
    read({ "base.esm", "first.esp", "second.omwaddon" }, { "grass.esp" });
    EXPECT_EQ(mReports.mFiles, (std::vector<std::string>{ "base.esm", "first.esp" }));
    EXPECT_EQ(modelOf("chair"), "first.nif");
    EXPECT_EQ(modelOf("table"), "");
}

TEST_F(ContentReadTest, aFileThatCannotBeReadThrowsByItsName) {
    for (const std::string file : { "missing.esp", "broken.esp", "notes.txt" }) {
        SCOPED_TRACE(file);
        try {
            read({ "base.esm", file });
            ADD_FAILURE() << "read";
        } catch (const std::runtime_error& failure) {
            EXPECT_NE(std::string_view(failure.what()).find(file), std::string_view::npos) << failure.what();
        }
    }
}

TEST_F(ContentReadTest, aReadingOnItsOwnThreadEndsInFinish) {
    Threads::ThreadSystem threads(2);
    ContentRead reading(threads, mDisk, list({ "base.esm", "first.esp" }), mVFS, mContent);
    reading.finish(mReports);
    EXPECT_EQ(modelOf("chair"), "first.nif");

    LoadedContent other;
    ContentRead failing(threads, mDisk, list({ "base.esm", "missing.esp" }), mVFS, other);
    EXPECT_THROW(failing.finish(mReports), std::runtime_error);

    // Never finished, as where the renderer refuses the card.
    LoadedContent abandoned;
    const ContentRead left(threads, mDisk, list({ "base.esm", "first.esp" }), mVFS, abandoned);
}
} // namespace
} // namespace MWWorld
