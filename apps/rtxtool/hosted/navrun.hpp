#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/vec3.hpp>

#include <apps/openmw/engine.hpp>
#include <apps/openmw/mwrender/rtx/rtxrun.hpp>
#include <apps/rtxtool/line/plans.hpp>
#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/exitstatus.hpp>
#include <apps/rtxtool/model/navbuild.hpp>
#include <apps/rtxtool/model/navquestions.hpp>
#include <apps/rtxtool/model/navrecord.hpp>
#include <apps/rtxtool/model/place.hpp>
#include <apps/rtxtool/model/walk.hpp>
#include <components/nav/corpus/tilecorpus.hpp>

#include "walker.hpp"
#include "walkerchoice.hpp"

namespace Disk {
class FileSystem;
}

namespace Threads {
class ThreadSystem;
}

namespace Nav {
struct AgentBounds;
}

namespace ESM {
struct Pathgrid;
}

namespace MWWorld {
class CellStore;
}

namespace RtxTool {
/// Tries the navigator in the game itself, and nobody looks: it asks the mesh of every place the edges of
/// Morrowind's own pathgrids, several a frame, or walks legs one after another.
///
/// A host of its own beside `Session`, which measures the frames of the stops it stands at: here a frame is only what
/// the game takes to change cells and to move a walker on.
class NavRun final : public MWRender::RtxRun, public OMW::EngineHost {
public:
    NavRun(Threads::ThreadSystem& threads, Disk::FileSystem& disk, const SessionRequest& request, NavAsk ask);

    /// Pinned: the renderer keeps a pointer to the setup, which answers to this.
    NavRun(const NavRun&) = delete;
    NavRun& operator=(const NavRun&) = delete;
    ~NavRun() override = default;

    std::unique_ptr<MWRender::Renderer> createRenderer(const MWRender::RendererSpec& spec) override;

    std::optional<float> getFrameStep() const override { return mStep; }

    void beforeFrame() override;

    bool showsScriptMessageBoxes() const override { return false; }

    std::optional<std::filesystem::path> getSavesFolder() const override { return mSaves; }

    std::optional<std::filesystem::path> getStoresFolder(const std::filesystem::path& /*cache*/) const override {
        return mStores;
    }

    std::optional<std::uint32_t> getSampleFrame() const override { return std::nullopt; }

    std::uint32_t getAccumulated() const override { return 0; }

    std::optional<Rtx::ReconstructionRequest> getReconstruction() const override { return std::nullopt; }

    std::optional<Rtx::ExposureRule> getExposure() const override { return std::nullopt; }

    std::optional<Upscaling::Upscale> getUpscale() const override { return std::nullopt; }

    bool wantsSecondWalk() const override { return false; }

    bool wantsFrameCopy() const override { return false; }

    std::optional<Rtx::AirClock> getHeldAir() const override { return std::nullopt; }

    void afterUpdate() override {}

    void frame(const MWRender::FrameContext& context, const MWRender::FrameReport& report) override {}

    std::string_view describeTitle() override { return {}; }

    /// Whether it asked or walked all it was to. A game that ended before did not.
    bool isDone() const { return mDone; }

    const EdgesRecord& getRecord() const { return mRecord; }

    const std::vector<WalkMet>& getWalks() const { return mWalks; }

    std::vector<Nav::CorpusTile> takeTiles() { return std::move(mTiles); }

    const NavQuestions& getQuestions() const { return mQuestions; }

    /// Only where it was asked for.
    const std::optional<NavBuild>& getBuild() const { return mBuild; }

private:
    /// A size the edges of a place are asked at.
    struct Size;

    /// Lists what there is to ask or to walk, once the world stands.
    void begin();

    /// Asks the place next in line, or answers false after the last.
    bool askNext();

    EdgesAsked askCell(const MWWorld::CellStore& cell, const ESM::Pathgrid& pathgrid, const Size& size);

    /// Asks each edge that `small` is refused and `large` is not once more, from where the larger stood: a node over a
    /// pillar or in the air is as far from the floor for both, and only the larger looks that far. One refused there
    /// too is a fault of the mesh.
    void askCrossed(
        const MWWorld::CellStore& cell,
        const ESM::Pathgrid& pathgrid,
        const Size& small,
        const Size& large,
        std::span<const EdgesAsked> asked
    );

    /// Does the next of what it is to do, or answers false where nothing is left.
    bool goOn();

    /// Moves the walker on, or stands the next, or answers false after the last.
    bool walkNext();

    /// The legs of the cell at `address` itself: from where each door lands to the nearest node of its pathgrid, and
    /// across that.
    void addLegsOf(const CellAddress& address);

    Threads::ThreadSystem& mThreads;
    Disk::FileSystem& mDisk;
    const MWRender::RtxSetup mInstalled;
    const std::optional<float> mStep;
    const std::filesystem::path mSaves;
    const std::optional<std::filesystem::path> mStores;
    const std::uint32_t mSeed;
    const NavAsk mAsk;

    WalkerChoice mChoice;
    bool mBegan = false;
    bool mDone = false;

    /// The places to stand in and how far the run is along them: a cell, whose neighbours outdoors are asked with it.
    std::vector<CellAddress> mPlaces;
    std::size_t mAt = 0;

    /// The legs to walk, and who walks the one before `mAt`.
    std::vector<Walk> mLegs;
    std::optional<Walker> mWalker;

    EdgesRecord mRecord;
    std::vector<WalkMet> mWalks;
    std::vector<Nav::CorpusTile> mTiles;
    NavQuestions mQuestions;
    std::optional<NavBuild> mBuild;
};
} // namespace RtxTool
