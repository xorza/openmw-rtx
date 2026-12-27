#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <components/misc/result.hpp>
#include <components/rtx/options/upscale.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/renderer/denoiserimage.hpp>
#include <components/rtx/renderer/framedigest.hpp>
#include <components/rtx/shaders/digest.h>

#include "scenedigest.hpp"

namespace Rtx
{
    struct FrameResult;
}

namespace RtxTool
{
    /// Which digested column of a frame moved: every channel of the trace at its binding, the
    /// direct one holding the composed frame, and last the numbers the frame handed the
    /// reconstruction.
    inline constexpr std::size_t sTracedColumns = Rtx::Shaders::DIGEST_IMAGES + 1;

    inline constexpr std::size_t sReconstructionColumn = Rtx::Shaders::DIGEST_IMAGES;

    constexpr std::string_view tracedName(const std::size_t column)
    {
        if (column < Rtx::sChannelCount)
            return Rtx::channelName(static_cast<Rtx::Channel>(column));

        return "reconstruction";
    }

    /// What a frame of a run computed and what it was handed, hashed, and what a previous run's
    /// hashes say about this one: `shot --against` for a run rather than a still, because a stale
    /// table or a history reprojected onto the wrong surface needs a second frame to show.
    ///
    /// Three things a frame, and the verdict is never the picture past an upscaler. The trace's own images
    /// and what the frame handed the reconstruction are what the tree computed, the same to the bit in two
    /// runs of one build. The picture is the same only where nothing reconstructed it: an upscaler keeps a
    /// history, and the smallest difference in what it was handed stays in its picture for the rest of the
    /// run, so its picture is compared for the record and a run under it is the same run where the trace and
    /// the scene are. The scene is hashed beside both, because a differing run has either drawn one scene
    /// two ways or been handed two, repaired in different places; a column per part, because "the layout
    /// moved" names no table. A hash and not a picture, because six hundred frames is a few hundred megabytes.
    ///
    /// The composed frame of a denoised run is not to the bit either, and not because of the tree: the
    /// card's own arithmetic under the wavelet is not (`docs/architecture.md`, the denoiser). A
    /// difference there alone is reported beside the verdict, and `shot` holds the picture to within a level.
    class FrameHashes
    {
    public:
        /// Reads what a previous run wrote, out of `file`. Throws `Rtx::InputError` where it cannot be read
        /// (`parse`).
        static FrameHashes read(const std::filesystem::path& file);

        /// Reads a table a previous run wrote, `text`, which `source` names in what is refused. Throws
        /// `Rtx::InputError` where it will not parse, so a truncated reference is a failure and not a run that
        /// silently matches nothing.
        static FrameHashes parse(std::string text, std::string_view source);

        /// A frame drawn: `parts` is what `SceneDigester::digest` made of the description that
        /// drew it, known as it is drawn, and `submitted` is what `Renderer::getFrameCount`
        /// numbered it, which is how `picture` finds the row once the picture has come back.
        void note(std::string_view view, std::uint32_t frame, std::uint64_t submitted, const ScenePartDigests& parts);

        /// Which row a picture landed on: the view and the frame the hashes file spells it as.
        /// The view is the row's own, and stands until the next `note`.
        struct Pictured
        {
            std::string_view mView;
            std::uint32_t mFrame = 0;
        };

        /// The frame numbered `finished.mFrame`, once it has come back with its picture, its
        /// digest and what reconstructed it. Nothing for a frame nobody noted, which a warm-up's
        /// is, and the row it landed on otherwise, so a caller keeping the picture itself can
        /// file it under the frame the report will name.
        std::optional<Pictured> picture(const Rtx::FrameResult& finished);

        /// Drops the rows whose picture will not come: what a run abandoned inside a stop leaves,
        /// so that its record holds the frames it drew and nothing else.
        void dropUnpictured();

        /// How many rows are noted and not yet pictured: what a stop that did not drain its ring
        /// leaves, and what `write` refuses to write.
        std::size_t countUnpictured() const;

        /// Writes every row, or says which path it could not write. Dies where a row has no
        /// picture: a file with a hash of nothing in it would compare as a frame that moved, and
        /// the ring is what was not drained.
        Result<void, std::string> write(const std::filesystem::path& file) const;

        std::size_t frameCount() const { return mFrames.size(); }

        /// What one view came to against `reference`.
        struct ViewDifference
        {
            std::string mView;
            std::uint32_t mFrames = 0;

            /// Frames where any traced column differs, in order: the renderer drew one scene two
            /// ways, or handed the reconstruction something else.
            std::vector<std::uint32_t> mTraceDiffering{};

            /// How many frames each traced column differs on, indexed as `tracedName`.
            std::array<std::uint32_t, sTracedColumns> mTracedDiffering{};

            /// Frames whose picture differs where nothing reconstructed it, in order.
            std::vector<std::uint32_t> mDiffering{};

            /// Frames whose picture differs past an upscaler, in order. Reported and never a verdict.
            std::vector<std::uint32_t> mReconstructedDiffering{};

            /// Frames of two denoised runs where the composed frame or the picture differs and no
            /// other column does, in order: what the card's arithmetic under the wavelet leaves.
            /// Reported and never a verdict.
            std::vector<std::uint32_t> mDenoisedDiffering{};

            /// How many frames of two denoised runs each of the denoiser's images differs on,
            /// indexed by `Rtx::DenoiserImage`: one that only one of the two wrote differs. What
            /// says where under the composed frame a difference began, the first stage it shows in.
            /// Reported and never a verdict, since the wavelet's are the card's arithmetic too.
            std::array<std::uint32_t, Rtx::sDenoiserImageCount> mDenoiserDiffering{};

            /// Frames where the scene differs, in order: its content or what its frame was traced with
            /// (`ScenePart::Content`, `ScenePart::Frame`).
            std::vector<std::uint32_t> mSceneDiffering{};

            /// Frames where the scene is the same and its layout is not, in order: the content stands in other
            /// slots, as it arrived in another order from the threads that prepare it. Reported and never a
            /// verdict: the pictures and the trace say whether the layout drew anything differently.
            std::vector<std::uint32_t> mLayoutDiffering{};

            /// How many frames each part differs on, indexed by `ScenePart`.
            std::array<std::uint32_t, static_cast<std::size_t>(ScenePart::Count)> mPartsDiffering{};

            /// Frames the two runs reconstructed differently — one upscaled and the other not, at
            /// another quality, or one denoised and the other not — which is two configurations
            /// and not one run twice.
            std::uint32_t mConfigurationDiffering = 0;

            /// Frames this run drew that the reference has no hash for, and the other way about.
            std::uint32_t mUnmatched = 0;

            /// Whether nothing the tree computed moved: not the trace, not a picture it drew
            /// itself, not a part of the scene, not the configuration, not the count of frames.
            /// The scene as well as the trace, because a trace the same over a scene that moved is a world
            /// handed over twice, which the report names the part of.
            bool same() const
            {
                return mTraceDiffering.empty() && mDiffering.empty() && mSceneDiffering.empty()
                    && mConfigurationDiffering == 0 && mUnmatched == 0;
            }
        };

        /// One entry per view this run drew, in the order it drew them, then one per view only the
        /// reference drew, in the reference's order, whose every frame is unmatched.
        std::vector<ViewDifference> against(const FrameHashes& reference) const;

        /// Whether `probe`, a still's frame traced again with the sample of its first pictured frame,
        /// differs from that frame in its surface or its motion. Traced with the same sample, the
        /// two are one frame however the eye's soft edges and the light were drawn, so a difference
        /// is other code: the driver swapping in one that computes an operation the build leaves to
        /// the device otherwise (`Rtx::pinModule`). Nothing where `view` has no pictured frame to hold it against,
        /// which is no answer that it stood.
        std::optional<bool> probeMoved(std::string_view view, const Rtx::FrameDigest& probe) const;

    private:
        struct Frame
        {
            std::string mView;
            std::uint32_t mFrame = 0;

            /// What reconstructed the picture, so a comparison knows whose it is.
            Rtx::Upscale mUpscale = Rtx::Upscale::Off;
            bool mDenoised = false;

            Misc::DigestWords mHash{};
            std::array<Misc::DigestWords, sTracedColumns> mTraced{};

            /// What the denoiser left, nothing of an image its filter did not run on this frame.
            std::array<std::optional<Misc::DigestWords>, Rtx::sDenoiserImageCount> mDenoiser{};
            ScenePartDigests mParts{};

            /// The renderer's own number for the frame, for `picture` alone; not written.
            std::uint64_t mSubmitted = 0;
            bool mPictured = false;
        };

        std::vector<Frame> mFrames;
    };

    /// The differing frames of one view, as a line for the report — or empty where it matched.
    std::string describeDifference(const FrameHashes::ViewDifference& difference);
}
