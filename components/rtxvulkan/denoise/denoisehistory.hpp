#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

#include <components/rtx/frame/historylength.hpp>
#include <components/rtx/renderer/denoiserimage.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/device/memory/imagearena.hpp>
#include <components/rtxvulkan/frame/tracepast.hpp>
#include <components/rtxvulkan/shaders/shared/shadow.h>

#include "temporalturns.hpp"

namespace Rtx
{
    class Device;

    /// Every image one camera's denoisers keep, named once: the table in `denoisehistory.cpp` gives
    /// each its format, its role, its grid and the filter it belongs to.
    enum class DenoiseImage : std::uint8_t
    {
        Colour,
        Moments,
        Blended,
        Narrow,
        Fill,
        FillBlended,
        FillNarrow,
        Fast,
        FastBlended,
        SkyShadowMoments,
        SkyShadowHistory,
        SkyShadowScratch,
        SkyShadowVisibility,
        SkyShadowTiles,
        SkyShadowPenumbra,
        SkyShadowMask,
        LampShadowMoments,
        LampShadowHistory,
        LampShadowScratch,
        LampShadowVisibility,
        LampShadowTiles,
        LampShadowPenumbra,
        LampShadowMask,
        SpecularMean,
        SpecularFast,
        SpecularFastBlended,
        PaneMean,
        PaneFast,
        PaneFastBlended,
        HistoryMatch,
    };

    inline constexpr std::size_t sDenoiseImages = static_cast<std::size_t>(DenoiseImage::HistoryMatch) + 1;

    /// The shadow denoiser's two fields: the sun's or a moon's rays, `CHANNEL_SHADOWED`, and the
    /// lamps', `CHANNEL_LAMPED`. Each has a history of its own, and the composite scales each light
    /// by its own field. Numbered as the passes are told (`SHADOW_FIELD_SKY`), which seeds each
    /// field's rounding apart.
    enum class ShadowField : std::uint8_t
    {
        Sky = Shaders::SHADOW_FIELD_SKY,
        Lamps = Shaders::SHADOW_FIELD_LAMPS,
    };

    inline constexpr std::size_t sShadowFields = static_cast<std::size_t>(ShadowField::Lamps) + 1;

    /// Everything one camera's denoisers keep, at one extent: the five temporal filters' histories, what
    /// each writes of a frame's own, and the wavelet's scratch. A chain's and not the passes', because
    /// the passes are pipelines every chain shares and a history is as big as the camera it follows.
    ///
    /// **One owner, one turn and one discard, from one table**: each filter's images are handed to its
    /// pass as one struct built from the frame's turn, what the frame writes whole (and, where a history
    /// is fresh, what it would have read) is discarded in one barrier ahead of every pass, and the table
    /// checks each image's format against its role: a history read back into its own blend is never
    /// stored in a format whose store may round toward nought (`Shaders::mayRoundTowardNought`).
    class DenoiseHistory
    {
    public:
        /// The images are the frame's targets, as the chain's are. Where `past` drops what a trace
        /// leaves, a pair is one image, which a frame both reads as last frame's and writes,
        /// and every frame must be fresh, so that it reads none.
        DenoiseHistory(const Device& device, TracePast past);

        /// What the history of a frame this size takes of the device's memory, and not the scratch
        /// its arena holds.
        static VkDeviceSize bytesAt(const Device& device, std::uint32_t width, std::uint32_t height, TracePast past);

        /// The images a frame this size writes and reads inside its own denoising and nothing after —
        /// the steps of a history's loop and the filters' scratch — appended to `into` in the table's
        /// order: in use from the denoiser's first pass to the digest that reads its answers
        /// (`FrameStep::Denoise` to `FrameStep::Digest`).
        static void declareScratch(std::uint32_t width, std::uint32_t height, std::vector<ArenaImage>& into);

        /// How many images `declareScratch` declares.
        static std::size_t getScratchCount();

        /// Makes room for a frame this size, anew: `TraceChain::resize` is what asks whether the size
        /// changed. A resize is a reset.
        void resize(std::uint32_t width, std::uint32_t height);

        /// Takes `scratch`, the images `declareScratch` declared as an arena placed them.
        void place(const ArenaRun& scratch);

        /// Says every history is worthless, until each filter next runs.
        void reset() { mTurns.reset(); }

        /// Takes the frame's time since the one before into the smoothed frame time the histories' spans are
        /// counted in frames by, and answers it (`Rtx::HistoryLength`).
        const HistoryLength& advanceLength(float sinceLast)
        {
            mLength.advance(sinceLast);
            return mLength;
        }

        /// Turns to the other half of every pair for the frame being recorded, number `frame`, on
        /// which `runs` run: which halves each filter reads and writes, which have nothing to read,
        /// and which frame wrote what they read.
        TemporalTurns::Step turn(const TemporalFlags& runs, std::uint32_t frame);

        /// Discards, in one barrier, what the filters that run this frame write whole, and what the
        /// fresh ones among them would have read. The last frame's accesses to all of it are behind
        /// the head barrier `CommandPool::begin` recorded.
        ///
        /// **Discarding a history that holds nothing is what makes a reset a statement about the
        /// history and not about the memory**: the first frame after a resize has nothing behind it,
        /// and an image nothing wrote is whatever the allocation held, in no layout at all.
        void discard(VkCommandBuffer commands, const TemporalTurns::Step& step) const;

        /// The accumulator's and the wavelet's images: the histories the accumulator reads and
        /// writes, the blend it hands the cascade, and the narrow image its later levels ping-pong
        /// through with the blend.
        struct AccumulateImages
        {
            const Image& mMomentsBefore;

            /// Read by the accumulator as last frame's and written by the cascade's first level — SVGF's
            /// feedback, so what carries forward is the filtered light. One image and not a pair: the
            /// read is behind the frame's barriers before the write.
            const Image& mColour;
            const Image& mMoments;

            /// This frame's bounce blended with the history, which the cascade filters. One image
            /// and not a pair, because nothing reads it after the frame that wrote it.
            const Image& mBlended;

            /// What the levels after the first write by turns with the blend, which nothing reads
            /// once the first level has.
            const Image& mNarrow;

            /// The share of the bounce that is the fill, through the same three: the mean, as
            /// `mColour` is held, the blend and the narrow image.
            const Image& mFill;
            const Image& mFillBlended;
            const Image& mFillNarrow;

            /// The fast means of the bounce and the fill (`ACCUMULATE_FAST`), which the accumulator
            /// reads as last frame's and the clamp writes, and the accumulator's blend of them, which
            /// the clamp reads at a pixel's neighbours as it writes the pixel's mean.
            const Image& mFast;
            const Image& mFastBlended;

            /// Which of each pixel's history taps are its surface (`ACCUMULATE_MATCH`), which the shadow
            /// tiles read.
            const Image& mMatch;

            bool mFresh;
        };

        /// One field of the shadow denoiser's: **six images of a frame's own and two that carry
        /// over**, the SDK's arrangement and the penumbra beside it. The mask pass packs the rays'
        /// bits and the tiles' penumbra, the temporal pass writes its blend into the scratch, the
        /// first filter level writes the history the next frame's temporal pass reads, the second
        /// writes the scratch again — where a cleared tile keeps the temporal pass's exact value —
        /// and the third writes what the composite reads.
        struct ShadowImages
        {
            const Image& mMomentsBefore;
            const Image& mMoments;
            const Image& mHistory;
            const Image& mScratch;
            const Image& mVisibility;

            /// One texel a tile of the classification, `SHADOW_WORKGROUP` pixels on a side, and one
            /// of the widest penumbra in the tile, which the mask pass writes.
            const Image& mTiles;
            const Image& mPenumbra;

            /// One word an 8×4 tile of the rays' bits.
            const Image& mMask;

            /// The accumulator's match (`AccumulateImages::mMatch`).
            const Image& mMatch;

            /// Which rays' bits these filter.
            ShadowField mField;

            bool mFresh;
        };

        /// A temporal layer's filter's (`TemporalLayerPass`), the glossy layer's or the pane's: the mean
        /// and its frame count, the last frame's and this one's; and the fast mean
        /// (`HISTORY_CLAMP_FAST`), which the filter reads as last frame's and the clamp writes, and the
        /// filter's blend of it, which the clamp reads at a pixel's neighbours as it writes the pixel's.
        struct LayerImages
        {
            const Image& mMeanBefore;
            const Image& mMean;
            const Image& mFast;
            const Image& mFastBlended;

            bool mFresh;
        };

        /// What the filters of the frame `turn` last turned to wrote, at each `DenoiserImage`, and null
        /// where its filter did not run, or its level of the cascade did not: the image then holds no filter's
        /// answer, but an older frame's, what another image left in its memory, or the light a sea's split pixels
        /// are blended from (`AtrousPass::Composing::mSplits`), which the composed frame shows.
        void written(std::array<const Image*, sDenoiserImageCount>& into) const;

        AccumulateImages accumulate(const TemporalTurns::Step& step) const;
        ShadowImages shadow(ShadowField field, const TemporalTurns::Step& step) const;
        LayerImages specular(const TemporalTurns::Step& step) const;
        LayerImages pane(const TemporalTurns::Step& step) const;

    private:
        const Device& mDevice;
        TracePast mPast;

        /// The half of a pair the last frame wrote, the half this frame writes, and the one image of
        /// what is not a pair.
        const Image& before(DenoiseImage image, const TemporalTurns::Step& step) const;
        const Image& now(DenoiseImage image, const TemporalTurns::Step& step) const;
        const Image& only(DenoiseImage image) const;

        /// What `image` discards from at its first use in a frame: as the arena says of scratch, and
        /// from nothing for an image of its own.
        const ImageUse& firstUseOf(DenoiseImage image) const;

        /// Indexed by `DenoiseImage`: both halves of a pair, the first alone of what is not one or
        /// where the past is dropped. Empty until `resize`, and for scratch, which `mScratch` holds.
        std::array<std::array<Image, 2>, sDenoiseImages> mImages;

        /// The images `declareScratch` declared, as the chain's arena placed them.
        ArenaRun mScratch;

        /// Started again by `resize`, so the first frame after one reads no image nothing wrote.
        TemporalTurns mTurns;
        HistoryLength mLength;

        /// What `turn` last handed out, which `written` reads.
        TemporalTurns::Step mLast;
    };
}
