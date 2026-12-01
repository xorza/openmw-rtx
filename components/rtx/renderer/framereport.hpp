#pragma once

#include <array>
#include <cassert>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <components/rtx/frame/reconstruction.hpp>
#include <components/rtx/shaders/gbuffer.h>

#include "framedigest.hpp"
#include "framezone.hpp"

namespace Rtx
{
    /// One stretch of a frame, measured by the device's own clock — what each dispatch and each
    /// structure build cost, which a wall clock around a submit cannot tell.
    struct GpuSpan
    {
        FrameZone mZone = FrameZone::Count;
        double mMs = 0.0;
    };

    /// The most of the device's counters one zone reads (`RunProfile::mZoneCounters`).
    inline constexpr std::uint32_t sMaxZoneCounters = 16;

    /// The most zones one frame may open: every zone there is, the tone pass of a summed run again,
    /// a second placement's, `Blas` to `Ground`, where a caller places the world again before it
    /// traces, which the game never does, and the bounce's and the landing's again for each bounce
    /// ray past the first. A frame that opens more is a broken contract, which `GpuTimer` asserts.
    inline constexpr std::uint32_t sMaxGpuZones = static_cast<std::uint32_t>(sFrameZoneCount) + 1
        + (static_cast<std::uint32_t>(FrameZone::Ground) - static_cast<std::uint32_t>(FrameZone::Blas) + 1)
        + 2 * (Shaders::MAX_BOUNCE_RAYS - 1);

    /// Where the device spent a frame, in the order the work was recorded, or nothing where it
    /// cannot write timestamps or the renderer was made to play (`RendererOptions::mReporting`).
    /// Owned by the report rather than borrowed from the timer that measured it: with
    /// `sFramesInFlight` in flight, the frame that takes this frame's slot begins its timer before
    /// this report is read.
    class GpuZones
    {
    public:
        void clear()
        {
            mCount = 0;
            mCounterNames = {};
            mCounters = {};
        }

        void add(const GpuSpan& span)
        {
            assert(mCount < sMaxGpuZones && "more zones than a frame may open");
            mSpans[mCount++] = span;
        }

        std::span<const GpuSpan> spans() const { return { mSpans.data(), mCount }; }

        /// What the device calls each counter the zones read, or nothing where they read none: the
        /// backend's names, which stand for as long as it does.
        std::span<const std::string_view> counterNames() const { return mCounterNames; }

        /// What the counters read over each span, `counterNames().size()` a span in the order of
        /// `spans`, or nothing where they read none.
        ///
        /// **The renderer's memory and not the report's**, so a played session's report, copied a
        /// few times a frame, carries no room for what it never reads. The timer writes it only when
        /// it resolves its slot's next frame, so it stands as `FrameResult::mPixels` does: until the
        /// `renderFrame` after the one the report was collected before.
        std::span<const double> counters() const { return mCounters; }

        void setCounters(std::span<const std::string_view> names, std::span<const double> values)
        {
            assert(names.size() <= sMaxZoneCounters && "more counters than a zone reads");
            assert(values.size() == names.size() * mCount && "not one reading of each counter a span");
            mCounterNames = names;
            mCounters = values;
        }

    private:
        std::array<GpuSpan, sMaxGpuZones> mSpans{};
        std::uint32_t mCount = 0;
        std::span<const std::string_view> mCounterNames;
        std::span<const double> mCounters;
    };

    /// The most shader modules one census tells apart: `Shaders::CENSUS_KERNELS`, which the backend
    /// holds to this.
    inline constexpr std::uint32_t sMaxCensusKernels = 96;

    /// Where a shader module stored a value that was not finite: the invocation that did, whose x and y a
    /// kernel over a frame's pixels takes from the pixel, and a launch from its ray. A vertex stage names none.
    struct NotFiniteAt
    {
        std::uint32_t mX = 0;
        std::uint32_t mY = 0;

        bool operator==(const NotFiniteAt&) const = default;
    };

    /// One shader module's stores that were not finite, and where the first frame they came in stored its first:
    /// the topmost, then the leftmost invocation, where a census says where (`Shaders::Census::mFirst`).
    struct NotFiniteStores
    {
        /// The module's name, which the backend keeps for as long as it lives.
        std::string_view mKernel;
        std::uint32_t mStores = 0;
        std::optional<NotFiniteAt> mFirst;
    };

    /// Stores whose value was a NaN or an infinity, by the shader module that wrote them — the
    /// backend's census, which every store of a float is counted into. Every one is a logic error: a
    /// history that takes one keeps it and spreads it to its neighbours a frame, so the picture goes
    /// black in blocks from there, and nothing on the way refuses it. Holds the modules that wrote
    /// one, in the order they were first added. Summed over a stop for `Check::Finite`.
    class NotFinite
    {
    public:
        /// Adds `stores` against `kernel`, beside what it holds already, and where they were first stored: the
        /// first a kernel came with is kept, the frame before's over the frame after's.
        void add(std::string_view kernel, std::uint32_t stores, std::optional<NotFiniteAt> first = std::nullopt)
        {
            if (stores == 0)
                return;

            for (std::uint32_t at = 0; at < mCount; ++at)
            {
                if (mKernels[at].mKernel == kernel)
                {
                    mKernels[at].mStores += stores;
                    if (!mKernels[at].mFirst.has_value())
                        mKernels[at].mFirst = first;
                    return;
                }
            }

            assert(mCount < sMaxCensusKernels && "more modules than a census tells apart");
            mKernels[mCount++] = NotFiniteStores{ .mKernel = kernel, .mStores = stores, .mFirst = first };
        }

        void add(const NotFinite& more)
        {
            for (const NotFiniteStores& kernel : more.kernels())
                add(kernel.mKernel, kernel.mStores, kernel.mFirst);
        }

        std::uint32_t total() const
        {
            std::uint32_t sum = 0;
            for (const NotFiniteStores& kernel : kernels())
                sum += kernel.mStores;
            return sum;
        }

        /// What `kernel` wrote, or nought where it wrote nothing.
        std::uint32_t of(std::string_view kernel) const
        {
            for (const NotFiniteStores& held : kernels())
                if (held.mKernel == kernel)
                    return held.mStores;
            return 0;
        }

        std::span<const NotFiniteStores> kernels() const { return { mKernels.data(), mCount }; }

    private:
        std::array<NotFiniteStores, sMaxCensusKernels> mKernels{};
        std::uint32_t mCount = 0;
    };

    /// One image of what a counting renderer kept of a frame (`NotFiniteFrame`).
    struct NotFiniteImage
    {
        /// How far a window reaches from its centre, its side, and its texels.
        static constexpr std::uint32_t sRadius = 4;
        static constexpr std::uint32_t sSide = 2 * sRadius + 1;
        static constexpr std::uint32_t sTexels = sSide * sSide;

        /// What a capture and a dump call it: a channel's name, `composed` for the frame the composite wrote,
        /// or a denoiser image's. Text that lives as long as the program.
        std::string_view mName;

        /// Whether its texels are the words a pass packed, and not floats.
        bool mWords = false;

        /// Its first texel that was not finite, the topmost and then the leftmost; never for words, which hold
        /// whatever their pass packed.
        std::optional<NotFiniteAt> mFirst;

        /// Its window around the frame's centre, a row at a time from the top left, four words a texel: a
        /// float's bits as the shaders load the texel, or the words. Nought past the frame's edge.
        std::array<std::array<std::uint32_t, 4>, sTexels> mTexels{};
    };

    /// What a renderer whose shaders count kept of the first frame whose census counted a store that was not
    /// finite by the time the denoiser's answers were read (`Renderer::takeNotFiniteFrame`): its images around
    /// the first texel that held one. The census's report comes back frames late, after later frames wrote
    /// over every one of them, so the renderer keeps them as the frame runs.
    struct NotFiniteFrame
    {
        /// Which frame, as `FrameResult::mFrame` numbers it, and the extent its images were read over.
        std::uint64_t mFrame = 0;
        std::uint32_t mWidth = 0;
        std::uint32_t mHeight = 0;

        /// The texel the windows stand around: the first image's first texel that was not finite, in
        /// `mImages`' order. Nothing where none held one, and then no window holds anything: what the census
        /// counted was written over by then, or was written into none of these images.
        std::optional<NotFiniteAt> mCentre;

        /// The images the frame had, in the order the frame writes them: the trace's channels, the
        /// denoiser's in the order its stages run, and the composed frame last.
        std::vector<NotFiniteImage> mImages;
    };

    struct FrameResult
    {
        /// Primary rays that hit something: what tells "the cell rendered" from "the camera faced
        /// away" without opening the image. Nought where the renderer plays (`RendererOptions::mReporting`).
        std::uint32_t mHits = 0;

        /// What the frame wrote that was not finite, by shader module, with what the frames before
        /// it wrote whose reports the renderer dropped uncollected, from a full ring or for a new
        /// world. Nothing where the shaders do not count (`ShaderSet::mCensus`).
        NotFinite mNotFinite;

        /// Pixels whose walk the trace cut short: a logic error, logged the first time it happens.
        std::uint32_t mWalksCut = 0;

        /// What the hold's own clock says the hold ran for at the least, in milliseconds: what
        /// `RenderProfile::mStressOverlapMs` asked or more, on a run that holds, and nought on one that does
        /// not. The loop's count less a step of its clock, and not the timer's zone around it, whose start no
        /// order holds ahead of the loop's.
        double mHeldMs = 0.0;

        /// How long the ring waited for this frame; nought where it was already done.
        double mWaitMs = 0.0;

        /// How many frames the ring held when this one was submitted, this one included — one
        /// where the caller waited the frame behind out first, two where it did not. What the
        /// bench's `overlap` figure is taken from, and the number a gate on two in flight asserts.
        std::uint32_t mInFlight = 0;

        GpuZones mGpu{};

        /// What put this frame back together, as the renderer resolved it.
        Reconstruction mReconstruction;

        /// Which frame this is, counted by the renderer from its first — the number
        /// `Renderer::getFrameCount` was about to hand the frame when it was drawn, so a caller
        /// that noted something about the frame then can find it now.
        std::uint64_t mFrame = 0;

        /// The picture, where `FrameOptions::mReadBack` asked for it, as `readPixels` lays it
        /// out; empty otherwise. The renderer's own memory: a report collected before a
        /// `renderFrame` reads until the `renderFrame` after that one.
        std::span<const std::uint8_t> mPixels;

        /// What the frame traced, digested, where `FrameOptions::mReadBack` asked; nothing
        /// otherwise.
        std::optional<FrameDigest> mDigest;
    };
}
