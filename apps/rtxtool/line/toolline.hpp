#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <apps/rtxtool/model/benchrun.hpp>
#include <apps/rtxtool/model/benchspec.hpp>
#include <apps/rtxtool/model/expectations.hpp>
#include <apps/rtxtool/model/film.hpp>
#include <apps/rtxtool/model/legselection.hpp>
#include <apps/rtxtool/model/tour.hpp>
#include <components/fallback/validate.hpp>
#include <components/files/multidircollection.hpp>
#include <components/measures/worldposition.hpp>
#include <components/rtx/frame/exposurerule.hpp>
#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/frame/surfaceview.hpp>
#include <components/rtx/renderer/renderer.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtx/world/frameworld.hpp>
#include <components/sky/weather.hpp>
#include <components/upscaling/upscaling.hpp>

namespace RtxTool {
/// What a frame is upscaled by when nobody names a mode. The one knob whose default is the
/// harness's own and not `settings-default.cfg`'s. Quality rather than Performance, so a plain
/// run is the renderer with everything on and not one that quietly quartered its pixels.
inline constexpr Upscaling::Upscale sUpscaleByDefault = Upscaling::Upscale::Quality;

/// An option's value, and whether the line or a configuration file named it rather than leaving
/// it at its default: what a verb reads where it answers an option nobody named another way.
template <class T>
struct Named {
    T mValue{};
    bool mNamed = false;
};

/// `--content-cache=game`: the stores the game keeps under the user's cache directory.
struct GameContentCache {
    bool operator==(const GameContentCache&) const = default;
};

/// `--content-cache=off`: no store, so every pass runs and every tile of the navigator is built.
struct NoContentCache {
    bool operator==(const NoContentCache&) const = default;
};

/// What `--content-cache` names: the game's stores, none, or a directory of the run's own.
using ContentCacheChoice = std::variant<GameContentCache, NoContentCache, std::filesystem::path>;

/// `--transparent-huge-pages`: what the system gives every mapping, or none (`Platform::Process::
/// refuseTransparentHugePages`), for a run that asks what a kernel that gives every mapping huge pages adds to the
/// heap's free memory.
enum class TransparentHugePages : std::uint8_t {
    System,
    Off,
};

/// What `--size` names.
struct FrameSize {
    std::uint32_t mWidth = 0;
    std::uint32_t mHeight = 0;
};

/// What `nav` tries the navigator with, or takes from it.
enum class NavMode : std::uint8_t {
    /// The mesh is asked the edges of the pathgrids.
    Edges,

    /// Walkers walk its legs.
    Walkers,

    /// Tiles are taken for a bench to build.
    Tiles,

    /// The world's tiles are built as the first start builds them, and timed.
    Build,

    /// The records of parts asked before are put together, in no game.
    Join,
};

/// Which share of the places a run of `nav` asks, where several share them out: every `mOf`th from `mIndex` on.
struct NavPart {
    std::uint32_t mIndex = 0;
    std::uint32_t mOf = 1;

    bool operator==(const NavPart&) const = default;
};

/// The command line, read once into what each option means, after the configuration files
/// filled what it left (`ToolOptions::read`): what every verb reads, in place of looking an
/// option up by its name. An option a run may leave unsaid is optional, or `Named` where its
/// default still stands for something; text that names nothing, `--pos=` or `--cell=`, is
/// none. Every spelling is refused here, with the option that named it.
struct ToolLine {
    /// What frames the world, which `frameFrom` makes a `Framed` of.
    struct Frame {
        /// `--size`, or where the line names none, `check`'s own frame under `check` (`sCheckFrame`) and `tour`'s
        /// under `tour` (`sTourFrame`).
        FrameSize mSize;
        float mFieldOfView = 0.0f;
        Named<std::int32_t> mDay;

        Named<Upscaling::Upscale> mUpscale{ .mValue = sUpscaleByDefault };

        /// `--upscaler`: which backend runs, FSR by default so a measured picture does not
        /// change with the card it was measured on.
        Named<Upscaling::UpscalerChoice> mUpscaler{ .mValue = Upscaling::UpscalerChoice::Fsr };

        std::optional<bool> mGrass;
        std::optional<float> mDistantCells;
        std::optional<bool> mDistantStatics;
        std::optional<float> mGamma;
        std::optional<bool> mHdr;

        /// `--memory-budget`, in bytes.
        std::optional<std::uint64_t> mMemoryBudget;

        /// `--cache-budget`, in bytes.
        std::optional<std::uint64_t> mCacheBudget;

        TransparentHugePages mTransparentHugePages = TransparentHugePages::System;

        /// `--hang-seconds`: how long without a frame is a hang over this run, nought for never. Not named, the
        /// profile's `crash hang seconds`.
        std::optional<std::chrono::seconds> mHangLimit;

        std::filesystem::path mPipelineCode;

        /// `--content-cache`.
        ContentCacheChoice mContentCache{};

        Rtx::SurfaceView mShow{};
        Rtx::ExposureRule mExposure;
        Named<bool> mHold;
        bool mVariants = false;

        /// What each of `sReconstructionSwitches` says, over a request's own defaults.
        Rtx::ReconstructionRequest mReconstruction;

        /// Which of the bounces' switches the line named: a window takes the rest from the player's
        /// settings, where its menu moves them.
        struct BouncesNamed {
            bool mIndirect = false;
            bool mBounceRays = false;
        };

        BouncesNamed mBouncesNamed;
    };

    /// Where a run stands, or which places it visits.
    struct Places {
        /// `--view`, `--cell`, `--pos` and `--look`: the one place a line names.
        std::string mView;
        CellAddress mCell;
        std::optional<Measures::WorldPosition> mPos;
        std::optional<Measures::WorldPosition> mLook;

        /// `--views`, split, or nothing where the line names none: `all` is every view, and a list
        /// that names none is refused (`chooseViews`). And `--suite`.
        std::optional<std::vector<std::string>> mViews;
        std::optional<std::string> mSuite;

        /// `--load-savegame`, or empty for a new game.
        std::filesystem::path mSave;
    };

    /// The sky the line names over every place it stages.
    struct Sky {
        std::optional<float> mHour;
        std::optional<::Sky::Weather> mWeather;
        std::optional<Rtx::AirClock> mAir;

        /// `--turn-weather`, in its order.
        std::vector<::Sky::Weather> mTurn;
    };

    /// What every run reads off the line beside its places: `sessionFor`.
    struct Session {
        bool mHud = false;
        bool mSpellHands = false;
        bool mVanity = false;
        std::int32_t mNightEye = 0;
        std::uint32_t mRandomSeed = 0;
    };

    /// How long a stop runs, and what `bench` writes beside its numbers.
    struct Bench {
        /// `--frames`, or nought where it was not named, and `--seconds`, which is the line's own or its
        /// default: only one of the two is named.
        std::uint32_t mFrames = 0;
        float mSeconds = 0.0f;

        /// How long a stop runs: its frames where the line names them and its seconds otherwise.
        BenchSpan getSpan() const { return mFrames > 0 ? BenchSpan::frames(mFrames) : BenchSpan::seconds(mSeconds); }

        float mWarmup = 0.0f;
        bool mWindow = false;
        bool mCounters = false;
        std::filesystem::path mJson;
        std::filesystem::path mFrameTimes;
        std::filesystem::path mTraces;
        std::filesystem::path mPerfControl;
        bool mPictures = false;
    };

    /// What `shot` draws besides the frame, and how often.
    struct Shot {
        std::uint32_t mAccumulate = 0;
        std::uint32_t mRepeat = 0;
        std::string mDoll;
        bool mMap = false;
    };

    /// How `noise` takes its frame, and what its other side changes.
    struct Noise {
        float mStrafe = 0.0f;
        float mWalk = 0.0f;
        std::uint32_t mCut = 0;

        /// `--versus` as written, and the reconstruction its side runs with
        /// (`ToolOptions::versus`), or nothing where the line names no other side.
        std::string mAsked;
        std::optional<Rtx::ReconstructionRequest> mVersus;
    };

    /// What a film's line states.
    struct Film {
        bool mPlan = false;

        /// How the film is paced, as the line names it: the step one over `--fps`, and
        /// `--length` or `FilmPacing::sLengthByDefault` where neither it nor `--speed` is named.
        /// The frame's field of view and aspect, the day and the weathers' turn are the run's,
        /// set where the run is framed.
        FilmPacing mPacing;

        bool mEncode = false;
    };

    /// What a tour is asked, as the line names it: its pacing, where the timescale and the grid's radius are the
    /// world's and set where the world stands; the legs it flies; and the frame time its plan's cost is worked
    /// out at.
    struct Tour {
        bool mPlan = false;
        TourPacing mPacing;
        LegSelection mLegs;
        float mFrameMs = 7.0f;

        /// The costs and signs that fail the run beside the faults (`--fail-on`).
        std::vector<const Vitals::Flag*> mFailOn;

        /// What the content is known to meet (`--expected`), which fails no run.
        Expectations mExpected;

        /// Whether the frames are held to the step, the world's second the wall's (`--pace=real`), or flown as
        /// fast as the card draws them.
        bool mPaced = false;
    };

    /// What `nav` does, and the one tile it takes or place it builds in `mEvery`.
    struct Nav {
        NavMode mMode = NavMode::Edges;

        /// Where `NavMode::Tiles` writes them.
        std::filesystem::path mTiles;
        std::uint32_t mEvery = 1;

        /// `--part`, or nothing for a run that asks everything and judges it.
        std::optional<NavPart> mPart;

        /// The folders `NavMode::Join` reads, one a part.
        std::vector<std::filesystem::path> mJoined;
    };

    /// `--cpus`: how many logical CPUs the process keeps to, or nothing for the performance cores'. All of them is more
    /// than any machine has.
    std::optional<std::size_t> mCpus;

    /// What the hosted game is started with, as `apps/openmw/main.cpp` reads it.
    struct Game {
        std::vector<std::string> mContent;
        Files::PathContainer mData;
        std::filesystem::path mDataLocal;
        std::vector<std::string> mFallbackArchives;
        Fallback::FallbackMap mFallback;
        std::vector<std::string> mGroundcover;
        std::string mEncoding;
    };

    bool mShaderSource = false;

    /// `--shaders`: a folder whose set the run reads in place of the build's own, or none.
    std::filesystem::path mShaders;
    bool mFolders = false;

    /// `info --prices`: what the device charges for what content stands in, after the device's report.
    bool mPrices = false;
    std::filesystem::path mResources;

    /// `--out`, or nothing for a folder named after the verb.
    std::optional<std::filesystem::path> mOut;

    /// `--against`, `--keys` and `--find`: what a verb reads besides.
    std::filesystem::path mAgainst;
    std::filesystem::path mKeys;
    std::string mFind;

    /// The layers named on the line, demanded where named (`Rtx::ValidationOptions::mDemanded`).
    Rtx::ValidationOptions mValidation;

    Frame mFrame;
    Places mPlaces;
    Sky mSky;
    Session mSession;
    Bench mBench;
    Shot mShot;
    Noise mNoise;
    Film mFilm;
    Tour mTour;
    Nav mNav;
    Game mGame;
};
} // namespace RtxTool
