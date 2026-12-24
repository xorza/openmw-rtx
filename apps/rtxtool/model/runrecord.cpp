#include "runrecord.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <components/files/conversion.hpp>
#include <components/platform/folder.hpp>
#include <components/platform/process.hpp>
#include <components/rtx/common/asserts.hpp>
#include <components/rtx/common/mebibytes.hpp>
#include <components/rtx/renderer/memoryreport.hpp>

#include "placefigures.hpp"
#include "placereport.hpp"
#include "premises.hpp"
#include "recordline.hpp"

namespace RtxTool
{
    namespace
    {
        /// What the device's video heap held by use, the frame's own memory among it.
        std::uint64_t heldByUse(const Rtx::MemoryUses& uses)
        {
            return uses.mFrame + uses.mEssential + uses.mContent;
        }

        /// The meshes the ring holds that stand in no placement, and their vertices, at every distance together.
        struct Unstood
        {
            std::uint64_t mMeshes = 0;
            std::uint64_t mVertices = 0;
        };

        Unstood unstoodOf(const Rtx::RingStanding& ring)
        {
            Unstood unstood;
            for (const Rtx::RingDistance& at : ring.mByDistance)
            {
                unstood.mMeshes += at.mMeshes - at.mMeshesStanding;
                unstood.mVertices += at.mVertices - at.mVerticesStanding;
            }
            return unstood;
        }

        std::uint64_t readerRoomOf(const Rtx::ReaderMemory& reader)
        {
            return reader.mLentBytes + reader.mSpareBytes + reader.mFiledBytes;
        }

        /// The place whose end found `key` at its most, or null where none found any: what a run's peak of a figure
        /// each stop's end measured names.
        template <class Key>
        const BenchPlace* peakOf(const std::vector<BenchPlace>& places, Key key)
        {
            const auto peak = std::max_element(places.begin(), places.end(),
                [&](const BenchPlace& a, const BenchPlace& b) { return key(a) < key(b); });
            return peak == places.end() || key(*peak) == 0 ? nullptr : &*peak;
        }

        /// A run's peak of each figure a stop's end measured, a line each, with the stop that found it. A figure no
        /// stop found is left out, as a renderer that does not say it.
        std::string describePeaks(const std::vector<BenchPlace>& places)
        {
            std::string out;
            if (const BenchPlace* const peak
                = peakOf(places, [](const BenchPlace& place) { return heldByUse(place.mHeld.mDevice.mUses); }))
                out += std::format("the device held at most {:.1f} MiB by use, at {}: {}\n",
                    Rtx::mebibytes(heldByUse(peak->mHeld.mDevice.mUses)), peak->mView,
                    Rtx::describeUses(peak->mHeld.mDevice.mUses));

            if (const BenchPlace* const peak = peakOf(places, [](const BenchPlace& place) {
                    return place.mHeld.mContent.mGeometryBytes + place.mHeld.mScene.mGeometryBytes;
                }))
            {
                const Rtx::ContentMemory& content = peak->mHeld.mContent;
                out += std::format(
                    "the geometry reached at most {:.2f} M vertices and {:.2f} M indices, at {}: {:.2f} M and {:.2f} M "
                    "of them resting, {:.2f} M and {:.2f} M in {} and {} holes; {:.1f} MiB on the host, {:.1f} MiB "
                    "on the device\n",
                    content.mVertexEnd / 1e6, content.mIndexEnd / 1e6, peak->mView, content.mRestingVertices / 1e6,
                    content.mRestingIndices / 1e6, (content.mVertexEnd - content.mVerticesUsed) / 1e6,
                    (content.mIndexEnd - content.mIndicesUsed) / 1e6, content.mVertexHoles, content.mIndexHoles,
                    Rtx::mebibytes(content.mGeometryBytes), Rtx::mebibytes(peak->mHeld.mScene.mGeometryBytes));
            }

            if (const BenchPlace* const peak
                = peakOf(places, [](const BenchPlace& place) { return unstoodOf(place.mHeld.mContent.mRing).mMeshes; }))
            {
                const Unstood unstood = unstoodOf(peak->mHeld.mContent.mRing);
                out += std::format(
                    "the ring held at most {} meshes standing in no placement, {:.2f} M vertices, at {}\n",
                    unstood.mMeshes, static_cast<double>(unstood.mVertices) / 1e6, peak->mView);
            }

            if (const BenchPlace* const peak
                = peakOf(places, [](const BenchPlace& place) { return readerRoomOf(place.mHeld.mContent.mReader); }))
            {
                const Rtx::ReaderMemory& reader = peak->mHeld.mContent.mReader;
                out += std::format("the reader held at most {:.1f} MiB of room for {:.1f} MiB of models, at {}\n",
                    Rtx::mebibytes(readerRoomOf(reader)),
                    Rtx::mebibytes(reader.mLentContentBytes + reader.mFiledContentBytes), peak->mView);
            }

            if (const BenchPlace* const peak
                = peakOf(places, [](const BenchPlace& place) { return place.mHeld.mGame.mLoadedCells; }))
                out += std::format("the game held at most {} cell stores loaded, at {}\n",
                    peak->mHeld.mGame.mLoadedCells, peak->mView);

            return out.empty() ? out : "\n" + out;
        }

        void removeEarlier(const std::filesystem::path& earlier)
        {
            std::error_code ignored;
            if (!earlier.empty())
                std::filesystem::remove(earlier, ignored);
        }
    }

    void RunRecord::begin(const SessionRequest& request, const std::optional<Platform::Process::MachineStalls>& machine)
    {
        mStart = Counters::atStart(machine);
        mHeader.mSuite = request.mSuite;
        mHeader.mAsserts = Rtx::sAssertsOn;
        mHeader.mSession = Platform::Process::desktopSession();
        mHeader.mMeasures = request.mMeasures;
        mHeader.mPlayed = request.mPlayed;
        mKeepsPictures = request.mKeepsPictures;
        mChecksAreFindings = request.mWatching.has_value();
        mHeader.mSetup = request.mSetup;
        mHeader.mStep = request.mStep;

        // Everything an earlier run wrote where this one writes goes before this one draws, as `noise` clears its
        // own: a run that dies before `finish` would leave the last run's hashes beside its own pictures for a later
        // `--against` to compare. The record and the hashes here, and each stop's files where the stops are known
        // (`expect`).
        if (const RecordFiles* const files = filesOf(request.mPurpose))
        {
            removeEarlier(files->mHashes);
            removeEarlier(files->mJson);
        }
    }

    void RunRecord::expect(const std::span<const Stop> stops, const SessionRequest& request)
    {
        mHeader.mHashed = std::ranges::any_of(stops, [](const Stop& stop) { return stop.mActions.mHash; });
        mHeader.mTurnsWeather
            = std::ranges::any_of(stops, [](const Stop& stop) { return !stop.mSchedule.mTurnThrough.empty(); });

        // A stop this run never reached would read as the last run's picture: each stop's files, and the measured
        // frames' pictures.
        std::error_code ignored;
        for (const Stop& stop : stops)
        {
            const Actions& actions = stop.mActions;
            for (const std::filesystem::path& file : { actions.mFrameTimes, actions.mMapTile })
                removeEarlier(file);
            if (actions.mCapture.has_value())
                removeEarlier(actions.mCapture->mFile);
            if (actions.mMean.has_value())
                removeEarlier(actions.mMean->mFile);
            if (actions.mDoll.has_value())
                removeEarlier(actions.mDoll->mFile);
        }

        if (request.mPictures.empty() || !std::filesystem::is_directory(request.mPictures, ignored))
            return;
        std::vector<std::filesystem::path> pictured;
        for (const std::filesystem::directory_entry& entry :
            Platform::listFolder(request.mPictures).value_or(std::vector<std::filesystem::directory_entry>()))
        {
            const std::string name = Files::pathToUnicodeString(entry.path().filename());
            const bool ofAStop = std::ranges::any_of(stops, [&](const Stop& stop) {
                constexpr std::string_view extension = ".png";
                const std::size_t from = stop.mPlace.mName.size() + 1;
                if (name.size() <= from + extension.size() || !name.starts_with(stop.mPlace.mName)
                    || name[from - 1] != '-' || !name.ends_with(extension))
                    return false;
                const std::string_view frame
                    = std::string_view(name).substr(from, name.size() - from - extension.size());
                return std::all_of(frame.begin(), frame.end(), [](char c) { return c >= '0' && c <= '9'; });
            });
            if (entry.is_regular_file(ignored) && ofAStop)
                pictured.push_back(entry.path());
        }
        for (const std::filesystem::path& path : pictured)
            removeEarlier(path);
    }

    void RunRecord::add(BenchPlace place)
    {
        // Read once the first place has loaded, which is the memory the frames walk.
        if (mPlaces.empty())
        {
            mHeader.mHugePageShare = Platform::Process::hugePageShare();
            mCompactionStalls = Platform::Process::compactionStalls();
            mReport += describeHeader(mHeader);
        }
        mPlaces.push_back(std::move(place));
        const BenchPlace& added = mPlaces.back();
        mReport += describePlace(added, mHeader.mMeasures);

        // **What the place spent**, its loading with its frames: the first from the program's start, and each after
        // it since the place before.
        mReport += describeCounted(mPlaces.size() == 1 ? "  since the program started" : "  since the place before",
            spentAt(mPlaces.size() - 1), added.mHeld.mCaches);
    }

    Counters RunRecord::spentAt(const std::size_t place) const
    {
        assert(place < mPlaces.size() && "a place the run has not measured");
        return mPlaces[place].mCounted.since(place == 0 ? mStart : mPlaces[place - 1].mCounted);
    }

    void RunRecord::checked(const Check check, const bool held)
    {
        ++mChecked;
        if (held)
            return;
        ++mFailed;
        mFailedChecks.push_back(check);
        if (!mChecksAreFindings)
            fail();
    }

    void RunRecord::skip(const Stop& stop, const std::string_view why)
    {
        mReport += std::format("\n{}: passed over, {}{}\n", stop.mPlace.mName.empty() ? "unnamed" : stop.mPlace.mName,
            why, stop.mWhenAbsent == WhenAbsent::Fails ? "" : ", which a run of every view does not fail on");
        mPassedOver.push_back(stop.mPlace.mName);
        if (stop.mWhenAbsent == WhenAbsent::Fails)
            fail();
    }

    void RunRecord::fail(const Stop& stop, const std::string_view why)
    {
        mReport += std::format("\n{}: failed, {}\n", stop.mPlace.mName.empty() ? "unnamed" : stop.mPlace.mName, why);
        fail();
    }

    SessionResult RunRecord::conclude(const Place* const left)
    {
        SessionResult result;
        result.mExitStatus = mStatus;
        result.mShelf = std::move(mShelf);
        result.mTraced = mTraced;
        result.mPlaces = mPlaces;
        result.mPassedOver = mPassedOver;
        result.mReport = mReport;
        if (left != nullptr)
            result.mLeft = *left;

        return result;
    }

    void RunRecord::finish(const SessionRequest& request)
    {
        mReport += describeTotal(mPlaces);

        // A run the kernel compacted memory under, said: on huge pages a compaction stalls the allocation that
        // asked, 50–60 ms inside a crossing, which is the machine's and not the renderer's. Kept on huge pages,
        // whose placement steadies every other figure.
        const std::optional<std::uint64_t> stalls = Platform::Process::compactionStalls();
        if (mCompactionStalls.has_value() && stalls.has_value() && *stalls > *mCompactionStalls)
            mReport += std::format(
                "\nthe kernel compacted memory {} times during the run, each a stalled allocation: "
                "a worst frame may be one\n",
                *stalls - *mCompactionStalls);

        // **What the process held of the system's memory at its peak**, resident and elsewhere together, the first
        // place that held as much.
        if (const BenchPlace* const peak = peakOf(mPlaces, [](const BenchPlace& place) {
                return place.mHeld.mHost.has_value() ? place.mHeld.mHost->mMemory.anonymousBytes() : 0;
            }))
            mReport += std::format("\nthe process's anonymous memory at its most, at {}:\n{}", peak->mView,
                describeHostMemory(*peak->mHeld.mHost));

        // **What the whole run spent**, the program's start with it: a run of one place has said it.
        if (mPlaces.size() > 1)
            mReport += '\n'
                + describeCounted("over the run, from the program's start", mPlaces.back().mCounted.since(mStart),
                    mPlaces.back().mHeld.mCaches);

        // **Each figure a stop's end measured, at the run's peak**, with the stop that found it: the device by use,
        // the geometry, the ring, the prepared images, the reader and the game.
        mReport += describePeaks(mPlaces);

        // **What a `check` run came to, in one line.** A suite asks every check at each of several
        // places, so the verdict is otherwise something a reader counts by hand.
        if (mChecked > 0)
            mReport += std::format("\n{} checks asked, {} failed\n", mChecked, mFailed);

        const RecordFiles* const files = filesOf(request.mPurpose);
        if (files != nullptr && !files->mHashes.empty() && wrote(mHashes.write(files->mHashes)))
            mReport += std::format(
                "\nwrote {} frame hashes to {}\n", mHashes.frameCount(), Files::pathToUnicodeString(files->mHashes));

        if (!request.mAgainst.empty())
        {
            mReport += std::format("\nagainst {}\n", Files::pathToUnicodeString(request.mAgainst));
            for (const FrameHashes::ViewDifference& difference : mHashes.against(mReference))
            {
                mReport += std::format("  {:<28} {}\n", difference.mView, describeDifference(difference));
                if (!difference.same())
                    differ();
            }
        }

        // **A record that measured no place is written all the same**: one that was not would leave the last run's
        // at its path, to be compared as this one's.
        saveOwed(request);
        bool written = true;
        for (const std::string& failure : mFiles.finish())
            written = wrote(Result<void, std::string>(Err{ failure })) && written;
        if (written && files != nullptr && !files->mJson.empty())
            mReport += "wrote " + Files::pathToUnicodeString(files->mJson) + '\n';
    }

    void RunRecord::save(const SessionRequest& request)
    {
        if (!mPlaces.empty())
            saveOwed(request);
    }

    void RunRecord::saveOwed(const SessionRequest& request)
    {
        const RecordFiles* const files = filesOf(request.mPurpose);
        if (files == nullptr || files->mJson.empty())
            return;

        const std::filesystem::path& json = files->mJson;
        if (!mHeaderSaved)
        {
            mFiles.write(json, recordHeaderLine(mHeader), FileWriter::As::Whole);
            mHeaderSaved = true;
        }
        for (; mPlacesSaved < mPlaces.size(); ++mPlacesSaved)
            mFiles.write(json, recordPlaceLine(mPlaces[mPlacesSaved], spentAt(mPlacesSaved)), FileWriter::As::Appended);
        if (mFindingCounts.has_value() && mFindingCounts != mCountsSaved)
        {
            mFiles.write(json, recordFindingsLine(*mFindingCounts), FileWriter::As::Appended);
            mCountsSaved = mFindingCounts;
        }
    }

    void RunRecord::writeBeside(const std::filesystem::path& path, std::string text)
    {
        mFiles.write(path, std::move(text), FileWriter::As::Whole);
    }

    void RunRecord::abandon(const SessionRequest& request)
    {
        fail();
        mHashes.dropUnpictured();
        finish(request);
    }

    bool RunRecord::wrote(const Result<void, std::string>& written)
    {
        if (written.isOk())
            return true;

        mReport += std::format("\n{}\n", written.error());
        fail();
        return false;
    }
}
