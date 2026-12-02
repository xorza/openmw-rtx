#include "tracedview.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <tuple>
#include <variant>

#include <MyGUI_ITexture.h>
#include <MyGUI_RenderFormat.h>
#include <osg/GL>
#include <osg/Image>
#include <osg/Vec3f>

#include <components/myguirtx/rendermanager.hpp>
#include <components/myguirtx/texture.hpp>
#include <components/rtx/frame/frameextents.hpp>
#include <components/rtx/mirror/cells/cellstreamer.hpp>
#include <components/rtx/renderer/frameimage.hpp>
#include <components/sceneutil/offscreenframing.hpp>

#include "classmasks.hpp"
#include "viewqueue.hpp"

namespace MWRender
{
    namespace
    {
        std::uint8_t channel(float value)
        {
            return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f));
        }

        /// The spec as the trace takes it. Bottom row first, which is what
        /// `OffscreenView::getTexture` promises and what the widgets showing one invert V for.
        Rtx::ViewRequest requestFor(const OffscreenViewSpec& spec, ViewKind kind)
        {
            osg::Node* const subject = kind == ViewKind::Subject ? &spec.mScene : nullptr;
            const ViewDescription described = describeView(spec.mMask);
            // Held to the frame's own sides, which every device chosen makes an image at: a map
            // tile is `[Map] local map resolution` times the raster scale, which nothing bounds.
            const auto sideOf = [](std::int32_t asked) {
                return static_cast<std::uint32_t>(
                    std::clamp(asked, 1, static_cast<std::int32_t>(Rtx::sLargestFrameSide)));
            };
            return Rtx::ViewRequest{
                .mWidth = sideOf(spec.mWidth),
                .mHeight = sideOf(spec.mHeight),
                .mRayMask = described.mRayMask,
                .mLamps = described.mLamps,
                .mFraming = spec.mFraming,
                .mLight = spec.mSun,
                .mClear = spec.mClearColour,
                .mRowOrder = Rtx::RowOrder::BottomFirst,
                .mSubject = subject,
                .mSubjectMask = spec.mMask,
            };
        }
    }

    TracedView::TracedView(const OffscreenViewSpec& spec, ViewKind kind, Rtx::PictureRenderer& backend,
        ViewQueue& views, MyGUIRtx::RenderManager& gui, Rtx::WalkContext& context, Rtx::SceneIdentities& identities)
        : mViews(views)
        , mTrace(backend, requestFor(spec, kind), context, identities)
        , mTexture(gui.takeTexture(views.nameView()))
    {
        const auto width = static_cast<std::int32_t>(mTrace.getWidth());
        const auto height = static_cast<std::int32_t>(mTrace.getHeight());
        mTexture->createManual(
            width, height, MyGUI::TextureUsage::Static | MyGUI::TextureUsage::Write, MyGUI::PixelFormat::R8G8B8A8);

        // The clear colour before anything has been traced: a view is shown from the frame it is made on and
        // drawn on a later one, and the alternative is a widget holding whatever the slot was cleared to.
        const std::uint8_t colour[4] = { channel(spec.mClearColour.r()), channel(spec.mClearColour.g()),
            channel(spec.mClearColour.b()), channel(spec.mClearColour.a()) };

        auto* pixels = static_cast<std::uint8_t*>(mTexture->lock(MyGUI::TextureUsage::Write));
        for (std::int32_t i = 0; i < width * height; ++i)
            std::memcpy(pixels + static_cast<std::ptrdiff_t>(i * 4), colour, sizeof(colour));
        mTexture->unlock();

        mViews.adopt(*this);
    }

    TracedView::~TracedView()
    {
        mViews.forget(*this);
    }

    std::optional<TracedView::Footprint> TracedView::footprintFromAbove() const
    {
        const auto* box = std::get_if<SceneUtil::Orthographic>(&mTrace.getFraming().mProjection);
        if (!isOfWorld() || box == nullptr)
            return std::nullopt;

        // Where the eye stands is the inverse view's translation; the box is centred on it.
        const osg::Vec3f eye = osg::Matrixd::inverse(mTrace.getView()).getTrans();
        const osg::Vec2f half(box->mWidth * 0.5f, box->mHeight * 0.5f);
        const osg::Vec2f centre(eye.x(), eye.y());
        return Footprint{ .mLow = centre - half, .mHigh = centre + half };
    }

    bool TracedView::coversFromAbove(const osg::Vec2f& over) const
    {
        const std::optional<Footprint> footprint = footprintFromAbove();
        return footprint.has_value() && footprint->mLow.x() <= over.x() && over.x() <= footprint->mHigh.x()
            && footprint->mLow.y() <= over.y() && over.y() <= footprint->mHigh.y();
    }

    bool TracedView::waitsForGround(const Rtx::CellStreamer& ring) const
    {
        const std::optional<Footprint> footprint = footprintFromAbove();
        return footprint.has_value() && ring.waitsUnder(footprint->mLow, footprint->mHigh);
    }

    MyGUI::ITexture& TracedView::getTexture() const
    {
        return *mTexture;
    }

    void TracedView::setExtent(std::int32_t width, std::int32_t height)
    {
        mTrace.setExtent(
            static_cast<std::uint32_t>(std::max(width, 1)), static_cast<std::uint32_t>(std::max(height, 1)));
    }

    void TracedView::sceneChanged()
    {
        // Nothing either way: a picture of the world is of the scene the mirror rebuilds every frame
        // regardless, and a subject is walked again on every `redraw`, the only time it is looked at.
    }

    void TracedView::redraw()
    {
        // Whatever is in the copy is a picture of the last redraw, and this is a new one.
        if (mCopyState != CopyState::NotWanted)
            mCopyState = CopyState::Queued;

        mAbandoned = false;
        mViews.redraw(*this);
    }

    void TracedView::abandon()
    {
        // The copy, where one is wanted, stays queued and so null: what the backend holds is the
        // trace before, which is not this redraw's.
        mAbandoned = true;
    }

    void TracedView::handOver(const osg::FrameStamp& posing, Rtx::Released& releasing)
    {
        assert(!mTrace.isOfWorld() && "a picture of the world handed over, whose scene is the world's");
        std::ignore = mTrace.rebuildSubject(posing, releasing);
    }

    void TracedView::draw(const Rtx::CellStreamer& ring, const osg::FrameStamp& posing, Rtx::Released& releasing)
    {
        if (!mTrace.isOfWorld())
        {
            if (!mTrace.rebuildSubject(posing, releasing))
                return;
        }

        // A copy is recorded only with a picture: one refused leaves the copy queued, which is null,
        // where the backend's copy is still the redraw's before.
        const bool keepCopy = mCopyState != CopyState::NotWanted;
        if (mTrace.traceInto(
                mTexture->getSlot(), keepCopy ? Rtx::OffscreenTrace::Copy::Kept : Rtx::OffscreenTrace::Copy::None)
            && keepCopy)
            mCopyState = CopyState::Recorded;

        // Into the next flush, the schedule's list being swapped out: a copy wanted waits for it.
        if (mTrace.awaitsImages())
            redraw();
    }

    void TracedView::keepCopy()
    {
        if (mCopyState != CopyState::NotWanted)
        {
            // A redraw given up is drawn again for whoever waits on its copy.
            if (mAbandoned)
                redraw();
            return;
        }

        // One image a view, made once: a map tile asks a copy of every picture it paints, and an image each
        // time was a quarter of a megabyte allocated a tile. Its reader keeps nothing of it (`PendingPaints::finish`).
        mCopyState = CopyState::Queued;
        const auto width = static_cast<std::int32_t>(mTrace.getWidth());
        const auto height = static_cast<std::int32_t>(mTrace.getHeight());
        if (mCopy == nullptr || mCopy->s() != width || mCopy->t() != height)
        {
            mCopy = new osg::Image;
            mCopy->allocateImage(width, height, 1, GL_RGBA, GL_UNSIGNED_BYTE);
        }
        std::memset(mCopy->data(), 0, mCopy->getTotalSizeInBytes());

        // The copy is left by the trace that is told to leave one, so a picture already traced
        // without it is traced again; one still queued carries it, and the host queues a view once.
        redraw();
    }

    const osg::Image* TracedView::getCopy()
    {
        // Nothing while the redraw is queued and not yet recorded: the backend would hand over the
        // copy the last trace left, which landed, as if it were this one's.
        //
        // The whole texture and not the extent, because the global map paints a whole cell from the copy.
        // Taken straight into the image the caller is handed, once the trace that made it has landed.
        if (mCopyState == CopyState::Recorded
            && mTrace.takeCopy(
                mTexture->getSlot(), std::span<std::uint8_t>(mCopy->data(), mCopy->getTotalSizeInBytes())))
            mCopyState = CopyState::Taken;

        return mCopyState == CopyState::Taken ? mCopy.get() : nullptr;
    }

}
