#include "framering.hpp"

#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>

#include <components/crashcatcher/crashnote.hpp>
#include <components/debug/debuglog.hpp>
#include <components/rtx/common/clock.hpp>
#include <components/rtx/renderer/framedigest.hpp>
#include <components/rtx/renderer/framereport.hpp>
#include <components/rtx/renderer/rendereroptions.hpp>
#include <components/rtxvulkan/device/bringup/physicaldevice.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/diagnostics/notfinitecensus.hpp>
#include <components/rtxvulkan/device/lifetime/timeline.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/queue/commands.hpp>
#include <components/rtxvulkan/device/queue/imageread.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>
#include <components/rtxvulkan/shaders/shared/counts.h>
#include <components/rtxvulkan/shaders/shared/traceconstants.h>

namespace Rtx
{
    FrameRecord::FrameRecord(const Device& device, const Reporting reporting)
        : mPlaceCommands(device.getPool().lend(1))
        , mTraceCommands(device.getPool().lend(1))
        , mTimer(device.getGraveyard(), device.getZoneCounters(), device.getFaults(), reporting == Reporting::Measured)
        , mCounts(Buffer::readBack(device.getMakers(), sizeof(Shaders::FrameCounts),
              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, "frame counts"))
        , mDebugVertices(
              device.getMakers(), BufferKind::HostWritten, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, "debug vertices")
    {
        if (reporting == Reporting::Measured)
            mDigestLanes = Buffer::readBack(
                device.getMakers(), DigestPass::sBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, "frame digest");
        if (device.getCensus() != nullptr)
            mNotFinite = Buffer::readBack(device.getMakers(), NotFiniteCensus::sBytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                "frame not-finite census");
    }

    namespace
    {
        /// A frame's picture read back, sized by the picture.
        GrowableBuffer makePicture(const Device& device)
        {
            return GrowableBuffer(device.getMakers(), BufferKind::ReadBack, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                "frame readback", GrowableBuffer::Exact{});
        }

        template <std::size_t... I>
        std::array<GrowableBuffer, sizeof...(I)> makePictures(const Device& device, std::index_sequence<I...>)
        {
            return { (static_cast<void>(I), makePicture(device))... };
        }
    }

    FrameRing::FrameRing(const Device& device, const Reporting reporting)
        : mDevice(device)
        , mSlots([&](FrameSlot) { return FrameRecord{ device, reporting }; })
        , mPictures(makePictures(device, std::make_index_sequence<sFrameSlots + 1>{}))
    {
        if (reporting == Reporting::Measured)
            mDigest.emplace(device);
        if (device.getCensus() != nullptr)
            mKeep.emplace(device);
    }

    FrameRecord& FrameRing::recording()
    {
        makeRoom();
        return slotOf(mFrame);
    }

    void FrameRing::makeRoom()
    {
        // The frame that last used the next slot has to be out of the way — waited for, its
        // burials collected, its results read or dropped — which is what caps the frames in flight
        // at the number of slots and what makes the slot `recording` hands back the caller's own.
        while (mFrame - mFinished >= sFrameSlots)
            finishOldest();
    }

    FrameRecord& FrameRing::begin()
    {
        FrameRecord& frame = recording();
        if (frame.mState.get() == FrameState::Begun)
            return frame;
        frame.mState.step(FrameState::Begun, FrameState::Idle);

        frame.mTimer.beginFrame(mFrame);
        frame.mPlacements = 0;
        frame.mReconstruction = Reconstruction{};
        frame.mReadBackBytes = 0;
        frame.mDigest = std::nullopt;

        frame.mCounts.writable<Shaders::FrameCounts>(0, 1).front() = Shaders::FrameCounts{};

        return frame;
    }

    void FrameRing::readPicture(FrameRecord& frame, const VkCommandBuffer commands, const Image& target)
    {
        frame.mState.expect(FrameState::Begun);
        assert(!isPictureOwed(mFrame) && "a picture written over one a report not yet taken spans");

        // Grown here and not at a resize, because most frames never ask.
        const VkDeviceSize bytes = target.getReadBytes();
        GrowableBuffer& picture = pictureOf(mFrame);
        picture.ensure(bytes);
        recordImageRead(
            mDevice.getPool(), commands, target, PresentTarget::sResting, PresentTarget::sResting, picture.get());
        frame.mReadBackBytes = bytes;
    }

    bool FrameRing::isPictureOwed(const std::uint64_t frame) const
    {
        for (std::uint32_t at = 0; at < mReportCount; ++at)
        {
            const FrameResult& report = mReports[(mReportsFirst + at) % sFrameSlots];
            if (!report.mPixels.empty() && report.mFrame % mPictures.size() == frame % mPictures.size())
                return true;
        }
        return false;
    }

    void FrameRing::readDigest(FrameRecord& frame, const VkCommandBuffer commands, const DigestImages& images,
        const std::uint32_t sampleFrame, const FrameDigest& facts, GpuTimer* const timer)
    {
        frame.mState.expect(FrameState::Begun);
        assert(mDigest.has_value() && "a digest asked of a renderer made reading nothing back");

        frame.mDigest = facts;
        frame.mDigest->mDenoiserTaken = images.getDenoiserTaken();
        mDigest->record(commands, images, sampleFrame, frame.mDigestLanes, timer);
    }

    void FrameRing::keepNotFinite(
        const VkCommandBuffer commands, const DigestImages& images, const std::uint32_t sampleFrame)
    {
        assert(isOpen() && "a keep recorded outside a frame");
        mKeep->record(commands, images, mFrame, sampleFrame);
    }

    std::optional<NotFiniteFrame> FrameRing::takeNotFiniteFrame()
    {
        if (!mKeep.has_value())
            return std::nullopt;

        finishAll();
        return mKeep->take();
    }

    VkCommandBuffer FrameRing::takePlaceCommands(FrameRecord& frame)
    {
        if (frame.mPlacements == frame.mPlaceCommands.size())
            frame.mPlaceCommands.add();

        return frame.mPlaceCommands[frame.mPlacements++];
    }

    Recording FrameRing::recordWorld(FrameRecord& frame)
    {
        frame.mState.expect(FrameState::Begun);
        return mDevice.getPool().begin(frame.mTraceCommands[0]);
    }

    void FrameRing::submit(FrameRecord& frame, Recording&& world)
    {
        assert(world.get() == frame.mTraceCommands[0] && "a frame submitted with another frame's recording");

        // A wait's access scope is the device's, so the counts need a dependency of their own. Every
        // frame and not only a counting one: a cut walk is reported whatever else is counted.
        frame.mCounts.orderForHostRead(world.get());

        if (const NotFiniteCensus* const census = mDevice.getCensus(); census != nullptr)
        {
            census->record(world.get(), frame.mNotFinite);
            frame.mNotFinite.orderForHostRead(world.get());
        }

        close(frame, true, std::move(world));
    }

    void FrameRing::skip()
    {
        FrameRecord& frame = slotOf(mFrame);
        close(frame, false, mDevice.getPool().begin(frame.mTraceCommands[0]));
    }

    void FrameRing::close(FrameRecord& frame, const bool traced, Recording&& world)
    {
        // The submit first, so one that throws leaves the slot begun and the ring where it stood for
        // the teardown that follows, which waits out only what was submitted: `recordWorld` says
        // why nothing goes on from a frame that threw.
        const std::uint64_t submitted = std::move(world).submit();
        frame.mState.step(FrameState::Submitted, FrameState::Begun);
        frame.mTraced = traced;
        frame.mSubmitted = submitted;
        ++mFrame;
        frame.mInFlight = static_cast<std::uint32_t>(mFrame - mFinished);
    }

    void FrameRing::finishOldest()
    {
        assert(mFinished < mFrame && "nothing in flight to finish");

        FrameRecord& frame = slotOf(mFinished);
        frame.mState.expect(FrameState::Submitted);

        const Crash::NoteScope noted("waiting for frame {}, submitted at {}", mFinished, frame.mSubmitted);
        const auto start = std::chrono::steady_clock::now();
        mDevice.getPool().waitFor(frame.mSubmitted, "a frame");
        const double waited = since(start, std::chrono::steady_clock::now());

        frame.mState.step(FrameState::Idle, FrameState::Submitted);

        if (!frame.mTraced)
        {
            ++mFinished;
            return;
        }

        // Read after the wait and never before: the counts are the device's, and the queries
        // are the device's clock.
        const Shaders::FrameCounts counted = *static_cast<const Shaders::FrameCounts*>(frame.mCounts.map());
        if (counted.mWalksCut > 0 && !mWalkCutLogged)
        {
            mWalkCutLogged = true;
            constexpr std::array<std::string_view, Shaders::WALK_RECORDS> sRecords{ "peel", "eye", "water" };
            Log line(Debug::Error);
            line << "the trace cut " << counted.mWalksCut << " pixels' walks short at " << Shaders::WALK_TURNS
                 << " turns, the last at the steps";
            for (std::uint32_t record = 0; record < Shaders::WALK_RECORDS; ++record)
                line << ' ' << sRecords[record] << ' '
                     << ((counted.mWalkCutSteps >> (record * Shaders::WALK_STEP_BITS))
                            & ((1u << Shaders::WALK_STEP_BITS) - 1u));
        }

        if (mReportCount == mReports.size())
        {
            mDropped.add(mReports[mReportsFirst].mNotFinite);
            mReportsFirst = (mReportsFirst + 1) % sFrameSlots;
            --mReportCount;
        }

        // Handed out as a span over the ring's own memory, which `pictureOf` says how long stands.
        const std::span<const std::uint8_t> pixels = frame.mReadBackBytes > 0
            ? std::span(static_cast<const std::uint8_t*>(pictureOf(mFinished).get().map()), frame.mReadBackBytes)
            : std::span<const std::uint8_t>();

        if (frame.mDigest.has_value())
            DigestPass::unpack(frame.mDigestLanes, *frame.mDigest);

        assert(counted.mMisses <= frame.mCountedRays && "more primary rays missed than were launched");

        NotFinite notFinite = std::exchange(mDropped, NotFinite{});
        if (const NotFiniteCensus* const census = mDevice.getCensus(); census != nullptr)
        {
            census->readInto(frame.mNotFinite, notFinite);
            census->readInto(frame.mNotFinite, mCounted);
        }

        FrameResult& report = mReports[(mReportsFirst + mReportCount) % sFrameSlots] = FrameResult{
            .mHits = frame.mCountedRays - counted.mMisses,
            .mNotFinite = notFinite,
            .mWalksCut = counted.mWalksCut,
            .mHeldMs = mDevice.getLogical().getPhysicalDevice().timestampMs(counted.mHeldTicks),
            .mWaitMs = waited,
            .mInFlight = frame.mInFlight,
            .mReconstruction = frame.mReconstruction,
            .mFrame = mFinished,
            .mPixels = pixels,
            .mDigest = frame.mDigest,
        };
        ++mReportCount;
        ++mFinished;
        frame.mTimer.resolve(report.mGpu);
    }

    std::optional<FrameResult> FrameRing::finishFrame()
    {
        // A frame the ring drained to make room has its report here already; waiting again would
        // wait the frame after it and hand back a report a frame ahead of the one asked about.
        while (mReportCount == 0 && mFinished < mFrame)
            finishOldest();

        return takeReport();
    }

    std::optional<FrameResult> FrameRing::collectFrame()
    {
        makeRoom();
        return takeReport();
    }

    std::optional<FrameResult> FrameRing::takeReport()
    {
        if (mReportCount == 0)
            return std::nullopt;

        const FrameResult report = mReports[mReportsFirst];
        mReportsFirst = (mReportsFirst + 1) % sFrameSlots;
        --mReportCount;
        return report;
    }

    void FrameRing::finishAll()
    {
        while (mFinished < mFrame)
            finishOldest();
    }

    void FrameRing::dropReports()
    {
        for (std::uint32_t at = 0; at < mReportCount; ++at)
            mDropped.add(mReports[(mReportsFirst + at) % sFrameSlots].mNotFinite);
        mReportCount = 0;
    }

    NotFinite FrameRing::takeCountedStores()
    {
        finishAll();
        mReportCount = 0;
        mDropped = NotFinite{};
        return std::exchange(mCounted, NotFinite{});
    }

}
