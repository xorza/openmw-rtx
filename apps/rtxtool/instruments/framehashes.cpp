#include "framehashes.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

#include <components/crashcatcher/crash.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/hashstate.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/common/error.hpp>
#include <components/rtx/renderer/framereport.hpp>

#include "digest.hpp"
#include "reportfile.hpp"
#include "wholenumber.hpp"

namespace RtxTool
{
    namespace
    {
        /// How many differing frames a report names before it stops counting them out.
        constexpr std::size_t sNamed = 6;

        /// The columns before the digests: the view, the frame, what upscaled the picture,
        /// whether the denoiser composed it, and the picture.
        constexpr std::size_t sNamedColumns = 5;

        constexpr std::string_view spellDenoised(const bool denoised)
        {
            return denoised ? "on" : "off";
        }

        constexpr std::size_t sColumns
            = sNamedColumns + sTracedColumns + Rtx::sDenoiserImageCount + static_cast<std::size_t>(ScenePart::Count);

        /// How a denoiser image no filter wrote on the frame is spelled, where a hash would be.
        constexpr std::string_view sNotWritten = "-";

        /// What a file opens with, and the one statement of what its columns are.
        std::string headerLine()
        {
            // The format's own number first, stepped where the columns keep their names and a
            // value changes its meaning — a digest hashed another way — so a file an older build
            // wrote is refused rather than compared.
            std::string header = "hashes 8: view,frame,upscale,denoise,picture";
            for (std::size_t column = 0; column < sTracedColumns; ++column)
                header += ',' + std::string(tracedName(column));
            for (const auto& [image, name] : Rtx::sDenoiserImageNames.mNames)
                header += ',' + std::string(name);
            for (const auto& [part, name] : sSceneParts.mNames)
                header += ',' + std::string(name);

            return header;
        }

        /// The first few of `frames` spelled out, and how many more there are.
        std::string nameFrames(const std::vector<std::uint32_t>& frames)
        {
            std::string named;
            for (std::size_t at = 0; at < std::min(sNamed, frames.size()); ++at)
                named += (at > 0 ? ", " : "") + std::to_string(frames[at]);

            if (frames.size() > sNamed)
                named += std::format(" and {} more", frames.size() - sNamed);

            return named;
        }

        /// Which columns moved and on how many frames, biggest first — or nothing where none did.
        template <std::size_t Count, class NameOf>
        std::string nameColumnsDiffering(const std::array<std::uint32_t, Count>& counts, const NameOf& nameOf)
        {
            std::vector<std::size_t> moved;
            for (std::size_t column = 0; column < counts.size(); ++column)
                if (counts[column] > 0)
                    moved.push_back(column);

            if (moved.empty())
                return {};

            // Stable, so that columns that moved on as many frames read in the order the table
            // lays them out rather than in whichever order the sort left them.
            std::stable_sort(moved.begin(), moved.end(),
                [&](const std::size_t left, const std::size_t right) { return counts[left] > counts[right]; });

            std::string named = " — ";
            for (std::size_t at = 0; at < moved.size(); ++at)
                named += std::format("{}{} {}", at > 0 ? ", " : "", nameOf(moved[at]), counts[moved[at]]);

            return named;
        }

        std::string joinClauses(const std::vector<std::string>& clauses)
        {
            std::string report;
            for (std::size_t at = 0; at < clauses.size(); ++at)
                report += (at > 0 ? "; " : "") + clauses[at];

            return report;
        }

        std::string_view partName(const std::size_t part)
        {
            return nameOf(static_cast<ScenePart>(part));
        }

        /// What differed and is not a verdict, a clause each.
        void describeUnjudged(const FrameHashes::ViewDifference& difference, std::vector<std::string>& clauses)
        {
            if (!difference.mReconstructedDiffering.empty())
                clauses.push_back(
                    std::format("the reconstructed picture differs on {} frames, which is the upscaler's and "
                                "not a verdict",
                        difference.mReconstructedDiffering.size()));

            if (!difference.mDenoisedDiffering.empty())
                clauses.push_back(
                    std::format("the composed frame differs on {} frames where nothing else did, which is the "
                                "card's arithmetic under the wavelet and not a verdict",
                        difference.mDenoisedDiffering.size()));

            // **In the order the stages run and not by count**, since the first that moved is where
            // to look and every one after it may only be following it.
            std::string denoiser;
            for (const auto& [image, name] : Rtx::sDenoiserImageNames.mNames)
                if (const std::uint32_t frames = difference.mDenoiserDiffering[static_cast<std::size_t>(image)];
                    frames > 0)
                    denoiser += std::format("{}{} {}", denoiser.empty() ? "" : ", ", name, frames);
            if (!denoiser.empty())
                clauses.push_back(std::format(
                    "the denoiser's images differ, in the order the frame writes them — {}, which is not a verdict",
                    denoiser));

            // Where the scene differs too, its clause names the parts.
            if (!difference.mLayoutDiffering.empty() && difference.mSceneDiffering.empty())
                clauses.push_back(std::format(
                    "the scene is the same and stands in other slots on {} frames, as its "
                    "content arrived in another order, which is not a verdict{}",
                    difference.mLayoutDiffering.size(), nameColumnsDiffering(difference.mPartsDiffering, partName)));
        }

        /// The numbers the frame handed the reconstruction, as one column: what a wrong sign on
        /// the jitter or a reset that never clears would move, and nothing in an image would.
        Misc::DigestWords digestHanded(const Rtx::FrameDigest& digest)
        {
            Misc::HashState words;
            words.add(digest.mJitterX);
            words.add(digest.mJitterY);
            words.add(digest.mFrameDeltaMs);
            words.add(digest.mReset);
            return words.getWords();
        }
    }

    void FrameHashes::note(const std::string_view view, const std::uint32_t frame, const std::uint64_t submitted,
        const ScenePartDigests& parts)
    {
        mFrames.push_back(
            Frame{ .mView = std::string(view), .mFrame = frame, .mParts = parts, .mSubmitted = submitted });
    }

    std::optional<FrameHashes::Pictured> FrameHashes::picture(const Rtx::FrameResult& finished)
    {
        // From the back, because the frame that came back is one of the last few noted.
        const auto row = std::find_if(mFrames.rbegin(), mFrames.rend(),
            [&](const Frame& held) { return held.mSubmitted == finished.mFrame && !held.mPictured; });
        if (row == mFrames.rend())
            return std::nullopt;

        assert(finished.mDigest.has_value() && "a frame read back without the digest the same option asks for");

        Misc::HashState digest;
        digest.add(finished.mPixels);
        row->mHash = digest.getWords();

        for (std::size_t image = 0; image < Rtx::Shaders::DIGEST_IMAGES; ++image)
            row->mTraced[image] = finished.mDigest->mImages[image];
        row->mTraced[sReconstructionColumn] = digestHanded(*finished.mDigest);

        for (std::size_t image = 0; image < Rtx::sDenoiserImageCount; ++image)
            row->mDenoiser[image] = (finished.mDigest->mDenoiserTaken & (1u << image)) != 0
                ? std::optional(finished.mDigest->mDenoiser[image])
                : std::nullopt;

        row->mUpscale = finished.mReconstruction.mUpscale;
        row->mDenoised = finished.mReconstruction.mFilter == Rtx::LightFilter::Renderer;
        row->mPictured = true;

        return Pictured{ .mView = row->mView, .mFrame = row->mFrame };
    }

    void FrameHashes::dropUnpictured()
    {
        std::erase_if(mFrames, [](const Frame& held) { return !held.mPictured; });
    }

    std::size_t FrameHashes::countUnpictured() const
    {
        return static_cast<std::size_t>(
            std::count_if(mFrames.begin(), mFrames.end(), [](const Frame& held) { return !held.mPictured; }));
    }

    Result<void, std::string> FrameHashes::write(const std::filesystem::path& file) const
    {
        Crash::contract(countUnpictured() == 0, "frames were noted and never pictured; the ring was not drained");

        // A view's name is the row's first field, so one with a comma is a row `read` cannot take
        // back: refused here, where the run still fails, and not at the next run's `--against`.
        for (const Frame& held : mFrames)
            if (held.mView.find(',') != std::string::npos)
                return Err{ "the view \"" + held.mView + "\" holds a comma, which a hash row cannot" };

        std::ostringstream out;
        out << headerLine() << '\n';

        for (const Frame& held : mFrames)
        {
            out << held.mView << ',' << held.mFrame << ',' << Rtx::sUpscaleNames.name(held.mUpscale) << ','
                << spellDenoised(held.mDenoised) << ',' << spellHash(held.mHash);
            for (const Misc::DigestWords& column : held.mTraced)
                out << ',' << spellHash(column);
            for (const std::optional<Misc::DigestWords>& image : held.mDenoiser)
                out << ',' << (image.has_value() ? spellHash(*image) : std::string(sNotWritten));
            for (const Misc::DigestWords& part : held.mParts)
                out << ',' << spellHash(part);

            out << '\n';
        }

        // **Answered, so the run fails and not only says so**: a reference that did not get
        // written and a command that still succeeded is the next run comparing against whatever
        // was at that path before.
        return writeReport(file, out.view());
    }

    FrameHashes FrameHashes::read(const std::filesystem::path& file)
    {
        std::string text;
        if (const Result<void, Platform::IoError> read = Platform::readWhole(file, text, Platform::sUnbounded);
            !read.isOk())
            throw Rtx::InputError(
                "could not read " + Files::pathToUnicodeString(file) + ": " + read.error().mCode.message());
        return parse(std::move(text), Files::pathToUnicodeString(file));
    }

    FrameHashes FrameHashes::parse(std::string text, const std::string_view source)
    {
        std::istringstream in(std::move(text));

        const auto fail = [&](const std::string& line) {
            return Rtx::InputError("cannot read " + std::string(source) + ": " + line);
        };

        std::string line;

        // **The header has to be this build's, exactly.** A file written before a column existed
        // would otherwise be compared column by column against one that has it, and every row would
        // read as a difference in a table nobody changed.
        if (!std::getline(in, line) || line != headerLine())
            throw fail(line);

        const auto readHash = [](const std::string_view field, Misc::DigestWords& into) {
            if (field.size() != 32)
                return false;

            for (std::int32_t half = 0; half < 2; ++half)
            {
                const std::optional<std::uint64_t> word
                    = wholeNumber<std::uint64_t>(field.substr(static_cast<std::size_t>(half) * 16, 16), 16);
                if (!word.has_value())
                    return false;
                into[static_cast<std::size_t>(half)] = *word;
            }

            return true;
        };

        // Cleared and refilled a line at a time, rather than allocated per line of a file a run
        // reads in full.
        std::vector<std::string_view> fields;

        FrameHashes held;
        while (std::getline(in, line))
        {
            if (line.empty())
                continue;

            fields.clear();
            for (std::size_t at = 0; at <= line.size();)
            {
                const std::size_t comma = std::min(line.find(',', at), line.size());
                fields.push_back(std::string_view(line).substr(at, comma - at));
                at = comma + 1;
            }

            // **Every line or none.** A reference read half way is one that matches the frames it
            // reached and says nothing about the rest, which reads as a pass.
            if (fields.size() != sColumns)
                throw fail(line);

            Frame frame;
            frame.mView = std::string(fields[0]);
            const std::optional<std::uint32_t> number = wholeNumber<std::uint32_t>(fields[1]);
            if (!number.has_value())
                throw fail(line);
            frame.mFrame = *number;

            const std::optional<Rtx::Upscale> upscale = Rtx::sUpscaleNames.named(fields[2]);
            if (!upscale.has_value())
                throw fail(line);
            frame.mUpscale = *upscale;

            if (fields[3] != spellDenoised(true) && fields[3] != spellDenoised(false))
                throw fail(line);
            frame.mDenoised = fields[3] == spellDenoised(true);

            if (!readHash(fields[4], frame.mHash))
                throw fail(line);
            frame.mPictured = true;

            for (std::size_t column = 0; column < sTracedColumns; ++column)
                if (!readHash(fields[sNamedColumns + column], frame.mTraced[column]))
                    throw fail(line);

            for (std::size_t image = 0; image < frame.mDenoiser.size(); ++image)
            {
                const std::string_view field = fields[sNamedColumns + sTracedColumns + image];
                if (field == sNotWritten)
                    continue;
                if (!readHash(field, frame.mDenoiser[image].emplace()))
                    throw fail(line);
            }

            for (std::size_t part = 0; part < frame.mParts.size(); ++part)
                if (!readHash(
                        fields[sNamedColumns + sTracedColumns + Rtx::sDenoiserImageCount + part], frame.mParts[part]))
                    throw fail(line);

            // **A view's rows in frame order, because `against` finds a frame by searching
            // them.** A run writes them so; a file edited into another order is refused rather
            // than compared as a run that shares no frames.
            if (!held.mFrames.empty() && held.mFrames.back().mView == frame.mView
                && held.mFrames.back().mFrame >= frame.mFrame)
                throw fail(line);

            held.mFrames.push_back(std::move(frame));
        }

        return held;
    }

    std::optional<bool> FrameHashes::probeMoved(const std::string_view view, const Rtx::FrameDigest& probe) const
    {
        const auto first = std::find_if(
            mFrames.begin(), mFrames.end(), [&](const Frame& frame) { return frame.mView == view && frame.mPictured; });
        if (first == mFrames.end())
            return std::nullopt;

        return std::ranges::any_of(std::array{ Rtx::Channel::Surface, Rtx::Channel::Motion }, [&](Rtx::Channel still) {
            return probe.mImages[Rtx::indexOf(still)] != first->mTraced[Rtx::indexOf(still)];
        });
    }

    std::vector<FrameHashes::ViewDifference> FrameHashes::against(const FrameHashes& reference) const
    {
        // Each view of the reference as the stretch of rows it drew, in frame order (`note` writes a stop's
        // rows as it draws them and `read` refuses a file laid out otherwise), so a frame is found by its
        // view's stretches and not by a walk over every row. A view drawn twice has two, and the first that
        // holds the frame's number answers.
        struct Stretch
        {
            std::string_view mView;
            std::size_t mFrom = 0;
            std::size_t mTo = 0;
        };

        std::vector<Stretch> stretches;
        for (std::size_t at = 0; at < reference.mFrames.size(); ++at)
        {
            if (stretches.empty() || stretches.back().mView != reference.mFrames[at].mView)
                stretches.push_back(Stretch{ .mView = reference.mFrames[at].mView, .mFrom = at, .mTo = at + 1 });
            else
                stretches.back().mTo = at + 1;

            assert((stretches.back().mTo - stretches.back().mFrom < 2
                       || reference.mFrames[at - 1].mFrame < reference.mFrames[at].mFrame)
                && "a reference's view out of frame order, which `note` never writes and `read` refuses");
        }

        // One entry a view, however many stretches this run drew it in, and beside each how many of
        // its frames the reference holds: what the reference drew of the view and this run did not
        // is the reference's count less those.
        std::vector<ViewDifference> differences;
        std::vector<std::uint32_t> matched;
        std::size_t current = 0;

        for (const Frame& held : mFrames)
        {
            if (differences.empty() || differences[current].mView != held.mView)
            {
                const auto known = std::find_if(differences.begin(), differences.end(),
                    [&](const ViewDifference& difference) { return difference.mView == held.mView; });
                current = static_cast<std::size_t>(known - differences.begin());
                if (known == differences.end())
                {
                    differences.push_back(ViewDifference{ .mView = held.mView });
                    matched.push_back(0);
                }
            }

            ViewDifference& difference = differences[current];
            ++difference.mFrames;

            auto found = reference.mFrames.end();
            for (const Stretch& stretch : stretches)
            {
                if (stretch.mView != held.mView)
                    continue;
                const auto from = reference.mFrames.begin() + static_cast<std::ptrdiff_t>(stretch.mFrom);
                const auto to = reference.mFrames.begin() + static_cast<std::ptrdiff_t>(stretch.mTo);
                const auto at = std::lower_bound(from, to, held.mFrame,
                    [](const Frame& was, const std::uint32_t frame) { return was.mFrame < frame; });
                if (at != to && at->mFrame == held.mFrame)
                {
                    found = at;
                    break;
                }
            }

            if (found == reference.mFrames.end())
            {
                ++difference.mUnmatched;
                continue;
            }
            ++matched[current];

            if (found->mUpscale != held.mUpscale || found->mDenoised != held.mDenoised)
                ++difference.mConfigurationDiffering;

            // **The composed frame of two denoised runs is the wavelet's, and the card's arithmetic
            // under it is not to the bit** (`docs/architecture.md`). A difference there where
            // every other column agrees is that arithmetic; where another column moved too, the
            // composed frame is only following it and is named with the trace.
            const bool denoised = found->mDenoised && held.mDenoised;
            const std::size_t composed = Rtx::indexOf(Rtx::Channel::Direct);

            bool anyTraced = false;
            for (std::size_t column = 0; column < sTracedColumns; ++column)
            {
                if (found->mTraced[column] == held.mTraced[column] || (denoised && column == composed))
                    continue;

                ++difference.mTracedDiffering[column];
                anyTraced = true;
            }

            const bool composedMoved = found->mTraced[composed] != held.mTraced[composed];
            if (anyTraced)
            {
                difference.mTraceDiffering.push_back(held.mFrame);
                if (denoised && composedMoved)
                    ++difference.mTracedDiffering[composed];
            }

            // **Whose picture it is decides which list it goes on.** Where either run put an upscaler
            // between the trace and the picture, the picture is the upscaler's, and two runs of
            // one build are allowed to disagree about it. Where both were denoised, it is the
            // composed frame's.
            const bool pictureMoved = found->mHash != held.mHash;
            const bool upscaled = Rtx::upscales(found->mUpscale) || Rtx::upscales(held.mUpscale);
            if (pictureMoved && upscaled)
                difference.mReconstructedDiffering.push_back(held.mFrame);
            else if (pictureMoved && !denoised)
                difference.mDiffering.push_back(held.mFrame);

            if (denoised && !anyTraced && (composedMoved || (pictureMoved && !upscaled)))
                difference.mDenoisedDiffering.push_back(held.mFrame);

            if (denoised)
                for (std::size_t image = 0; image < held.mDenoiser.size(); ++image)
                    if (found->mDenoiser[image] != held.mDenoiser[image])
                        ++difference.mDenoiserDiffering[image];

            // **The content and the frame are the verdict, the layout says where**: which slot a mesh or a texture
            // stands in follows the order the preparing threads finished in, which two runs of one build do not
            // share.
            bool anyPart = false;
            for (std::size_t part = 0; part < held.mParts.size(); ++part)
            {
                if (found->mParts[part] == held.mParts[part])
                    continue;

                ++difference.mPartsDiffering[part];
                anyPart = true;
            }

            const auto differs = [&](const ScenePart part) {
                return found->mParts[static_cast<std::size_t>(part)] != held.mParts[static_cast<std::size_t>(part)];
            };
            if (differs(ScenePart::Content) || differs(ScenePart::Frame))
                difference.mSceneDiffering.push_back(held.mFrame);
            else if (anyPart)
                difference.mLayoutDiffering.push_back(held.mFrame);
        }

        // **What the reference drew and this run did not**, which is a schedule that changed rather
        // than a picture that did: a run of fewer frames matches every frame it drew.
        for (std::size_t at = 0; at < differences.size(); ++at)
        {
            ViewDifference& difference = differences[at];
            const auto drawnThere = std::count_if(reference.mFrames.begin(), reference.mFrames.end(),
                [&](const Frame& was) { return was.mView == difference.mView; });
            const auto there = static_cast<std::uint32_t>(drawnThere);
            difference.mUnmatched += there > matched[at] ? there - matched[at] : 0;
        }

        // **And a view the reference drew and this run did not draw at all**, which no frame of
        // this run names: without its own entry a comparison would cover fewer views than it was
        // asked to and say nothing of the rest.
        const std::size_t drawn = differences.size();
        for (const Stretch& was : stretches)
        {
            const auto named = [&](const ViewDifference& difference) { return difference.mView == was.mView; };
            const auto last = differences.begin() + static_cast<std::ptrdiff_t>(drawn);
            if (std::any_of(differences.begin(), last, named))
                continue;

            if (const auto known = std::find_if(last, differences.end(), named); known != differences.end())
                known->mUnmatched += static_cast<std::uint32_t>(was.mTo - was.mFrom);
            else
                differences.push_back(ViewDifference{
                    .mView = std::string(was.mView), .mUnmatched = static_cast<std::uint32_t>(was.mTo - was.mFrom) });
        }

        return differences;
    }

    std::string describeDifference(const FrameHashes::ViewDifference& difference)
    {
        // **The scene is asked here too, though it does not fail the run.** Reporting only the
        // picture is what let a run be called identical while the description behind it moved on
        // every frame, which is the fault these columns were added for.
        if (difference.mFrames == 0)
            return std::format("not drawn by this run, {} frames of the reference's", difference.mUnmatched);

        std::vector<std::string> clauses;
        if (difference.same())
        {
            describeUnjudged(difference, clauses);
            if (clauses.empty())
                return std::format("{} frames, every one of them the same", difference.mFrames);

            clauses.insert(clauses.begin(),
                std::format("{} frames, the trace and the scene the same on every one", difference.mFrames));
            return joinClauses(clauses);
        }

        // **The trace first, because it is the verdict.** A picture that differs where the trace
        // differs is the same finding twice; one that differs where the trace did not is the
        // display chain, or the upscaler past it.
        if (!difference.mTraceDiffering.empty())
            clauses.push_back(std::format("the trace differs on {} of {} frames, at {}{}",
                difference.mTraceDiffering.size(), difference.mFrames, nameFrames(difference.mTraceDiffering),
                nameColumnsDiffering(difference.mTracedDiffering, tracedName)));

        if (!difference.mDiffering.empty())
            clauses.push_back(std::format("the picture differs on {} of {} frames, at {}", difference.mDiffering.size(),
                difference.mFrames, nameFrames(difference.mDiffering)));

        describeUnjudged(difference, clauses);

        // **Which of the two moved, which is what says where to look next.** A trace that differs
        // where the scene differs is a world handed over twice, and belongs to whatever staged it.
        // One that differs where the scene did not is the renderer under it.
        if (!difference.mSceneDiffering.empty())
        {
            std::string scene = std::format("the scene differs on {} frames", difference.mSceneDiffering.size());

            if (!difference.mTraceDiffering.empty())
            {
                const auto both = std::count_if(difference.mTraceDiffering.begin(), difference.mTraceDiffering.end(),
                    [&](const std::uint32_t frame) {
                        return std::binary_search(
                            difference.mSceneDiffering.begin(), difference.mSceneDiffering.end(), frame);
                    });

                scene += std::format(", {} of them among those the trace differs on", both);
            }

            // Last, because it is a list and anything appended after it would read as part of it.
            clauses.push_back(scene + nameColumnsDiffering(difference.mPartsDiffering, partName));
        }
        else if (!difference.mTraceDiffering.empty() || !difference.mDiffering.empty())
            clauses.push_back("the scene was the same on every frame");

        if (difference.mConfigurationDiffering > 0)
            clauses.push_back(
                std::format("the two runs reconstructed {} frames differently", difference.mConfigurationDiffering));

        if (difference.mUnmatched > 0)
            clauses.push_back(std::format("{} frames the two runs do not share", difference.mUnmatched));

        return joinClauses(clauses);
    }
}
