#include "compare.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <osg/Vec3f>

#include <components/debug/debugging.hpp>
#include <components/files/conversion.hpp>
#include <components/misc/result.hpp>
#include <components/rtx/image/colour.hpp>
#include <components/rtx/shaders/colour.h>

namespace RtxTool
{
    namespace
    {
        /// Whether the two have a picture each, of one size, so there is something to subtract.
        bool comparable(const PngImage& one, const PngImage& other)
        {
            return !one.getSamples().empty() && one.getWidth() == other.getWidth()
                && one.getHeight() == other.getHeight();
        }

        /// The light of the pixel whose first sample is `at`: the luminance of its channels decoded,
        /// so a ratio of two is a ratio of light and not of the levels the curve encoded it in. **By
        /// the curve itself and not a byte's table**, since a mean stands between the bytes.
        double lightOf(const PngImage& image, const std::size_t at)
        {
            const auto decoded = [&](const std::size_t channel) {
                return Rtx::Shaders::decodeSrgb(static_cast<float>(image.getSamples()[at + channel]) / 65535.0f);
            };
            return static_cast<double>(
                osg::Vec3f(decoded(0), decoded(1), decoded(2)) * Rtx::Shaders::LUMINANCE_WEIGHTS);
        }

        /// The difference of the pixel whose first sample is `at`: its worst colour channel, on the
        /// sixteen-bit scale. Colour only, because alpha is not the picture.
        std::uint32_t worstChannel(const PngImage& one, const PngImage& other, const std::size_t at)
        {
            std::uint32_t worst = 0;
            for (std::size_t channel = 0; channel < 3; ++channel)
            {
                const auto a = static_cast<std::int32_t>(one.getSamples()[at + channel]);
                const auto b = static_cast<std::int32_t>(other.getSamples()[at + channel]);
                worst = std::max(worst, static_cast<std::uint32_t>(std::abs(a - b)));
            }

            return worst;
        }

        /// How a difference reads on one line.
        std::string describe(const FrameDifference& difference)
        {
            if (difference.mMismatched)
                return "of another size than its reference";

            if (difference.same())
                return "same";

            return std::format(
                "differs: worst {} of 255 on {:.2f}% of the pixels", difference.mWorst, difference.getPercent());
        }
    }

    double FrameDifference::getPercent() const
    {
        return mTotal == 0 ? 0.0 : static_cast<double>(mDiffering) / static_cast<double>(mTotal) * 100.0;
    }

    FrameDifference compareFrames(const PngImage& before, const PngImage& after)
    {
        if (!comparable(before, after))
            return FrameDifference{ .mMismatched = true };

        FrameDifference difference;
        difference.mTotal = std::uint64_t{ before.getWidth() } * before.getHeight();

        for (std::size_t at = 0; at + 3 < before.getSamples().size(); at += 4)
        {
            const std::uint32_t worst = worstChannel(before, after, at);
            if (worst > 0)
            {
                ++difference.mDiffering;
                difference.mWorst = std::max(difference.mWorst, (worst + sSamplesPerLevel - 1) / sSamplesPerLevel);
            }
        }

        return difference;
    }

    PictureVerdict judgePicture(const FrameDifference& difference, const PictureRule rule)
    {
        if (rule == PictureRule::Hashed)
            return PictureVerdict::Measured;

        if (difference.mMismatched)
            return PictureVerdict::NoReference;

        if (difference.same())
            return PictureVerdict::Same;

        if (difference.mWorst <= sDenoiserNoiseLevels)
            return PictureVerdict::WithinDenoiserNoise;

        return PictureVerdict::Moved;
    }

    PictureError measureError(const PngImage& picture, const PngImage& reference)
    {
        if (!comparable(picture, reference))
            return PictureError{ .mMismatched = true };

        // On the sixteen-bit scale, so a mean's fraction of a level is counted and not rounded away.
        std::vector<std::uint64_t> counts(65536);
        std::uint64_t sum = 0;
        for (std::size_t at = 0; at + 3 < picture.getSamples().size(); at += 4)
        {
            const std::uint32_t worst = worstChannel(picture, reference, at);
            ++counts[worst];
            sum += worst;
        }

        const std::uint64_t pixels = std::uint64_t{ picture.getWidth() } * picture.getHeight();

        // Counted in whole pixels, rounded up: at least ninety-nine in a hundred are within it.
        const std::uint64_t needed = (pixels * 99 + 99) / 100;
        std::uint64_t within = 0;
        std::uint32_t sample = 0;
        while ((within += counts[sample]) < needed)
            ++sample;

        constexpr auto perLevel = static_cast<double>(sSamplesPerLevel);
        return PictureError{
            .mMean = static_cast<double>(sum) / perLevel / static_cast<double>(pixels),
            .mP99 = static_cast<double>(sample) / perLevel,
        };
    }

    std::optional<TileNoise> worstTile(
        const PngImage& frame, const PngImage& frameMean, const PngImage& bar, const PngImage& barLimit)
    {
        if (!comparable(frame, frameMean) || !comparable(frame, bar) || !comparable(frame, barLimit))
            return std::nullopt;

        const std::uint32_t side = (frame.getHeight() + sNoiseTileRows - 1) / sNoiseTileRows;
        const std::uint32_t columns = (frame.getWidth() + side - 1) / side;
        const std::uint32_t rows = (frame.getHeight() + side - 1) / side;

        // Each tile's two sums on the sixteen-bit scale, a tile a row of them.
        struct Sums
        {
            std::uint64_t mNoise = 0;
            std::uint64_t mBar = 0;
            std::uint64_t mPixels = 0;
        };
        std::vector<Sums> tiles(std::size_t{ columns } * rows);
        for (std::uint32_t y = 0; y < frame.getHeight(); ++y)
            for (std::uint32_t x = 0; x < frame.getWidth(); ++x)
            {
                const std::size_t at = (std::size_t{ y } * frame.getWidth() + x) * 4;
                Sums& tile = tiles[std::size_t{ y / side } * columns + x / side];
                tile.mNoise += worstChannel(frame, frameMean, at);
                tile.mBar += worstChannel(bar, barLimit, at);
                ++tile.mPixels;
            }

        constexpr auto perLevel = static_cast<double>(sSamplesPerLevel);
        std::optional<TileNoise> worst;
        for (std::uint32_t row = 0; row < rows; ++row)
            for (std::uint32_t column = 0; column < columns; ++column)
            {
                const Sums& tile = tiles[std::size_t{ row } * columns + column];
                const double pixels = static_cast<double>(tile.mPixels) * perLevel;
                const TileNoise here{ .mX = column * side,
                    .mY = row * side,
                    .mSide = side,
                    .mNoise = static_cast<double>(tile.mNoise) / pixels,
                    .mBarNoise = static_cast<double>(tile.mBar) / pixels };
                if (!worst.has_value() || here.mNoise > worst->mNoise)
                    worst = here;
            }

        return worst;
    }

    std::optional<double> fireflyShare(const PngImage& picture, const PngImage& reference)
    {
        if (!comparable(picture, reference))
            return std::nullopt;

        const auto floor = static_cast<double>(Rtx::toLinear(sNoiseFireflyFloor));
        const std::size_t pixels = std::size_t{ picture.getWidth() } * picture.getHeight();
        std::size_t fireflies = 0;
        for (std::size_t at = 0; at < pixels * 4; at += 4)
        {
            const double light = lightOf(picture, at);
            const double truth = lightOf(reference, at);
            fireflies += light > sNoiseFireflyRatio * truth && light - truth >= floor ? 1 : 0;
        }

        return 1000.0 * static_cast<double>(fireflies) / static_cast<double>(pixels);
    }

    std::optional<double> blurredDifference(const PngImage& picture, const PngImage& reference, const float sigma)
    {
        if (!comparable(picture, reference))
            return std::nullopt;

        const auto radius = static_cast<std::int32_t>(std::ceil(3.0f * sigma));
        std::vector<float> kernel(static_cast<std::size_t>(2 * radius + 1));
        float total = 0.0f;
        for (std::int32_t at = -radius; at <= radius; ++at)
        {
            const float weight = std::exp(-0.5f * static_cast<float>(at * at) / (sigma * sigma));
            // An index from signed steps, whole and in range before it is widened.
            // NOLINTNEXTLINE(bugprone-misplaced-widening-cast)
            kernel[static_cast<std::size_t>(at + radius)] = weight;
            total += weight;
        }
        for (float& weight : kernel)
            weight /= total;

        const auto width = static_cast<std::int32_t>(picture.getWidth());
        const auto height = static_cast<std::int32_t>(picture.getHeight());
        const auto index = [&](std::int32_t x, std::int32_t y) {
            return (static_cast<std::size_t>(std::clamp(y, 0, height - 1)) * picture.getWidth()
                       + static_cast<std::size_t>(std::clamp(x, 0, width - 1)))
                * 3;
        };

        std::vector<float> difference(std::size_t{ picture.getWidth() } * picture.getHeight() * 3);
        for (std::size_t pixel = 0; pixel < std::size_t{ picture.getWidth() } * picture.getHeight(); ++pixel)
            for (std::size_t channel = 0; channel < 3; ++channel)
                difference[pixel * 3 + channel] = (static_cast<float>(picture.getSamples()[pixel * 4 + channel])
                                                      - static_cast<float>(reference.getSamples()[pixel * 4 + channel]))
                    / static_cast<float>(sSamplesPerLevel);

        std::vector<float> across(difference.size());
        for (std::int32_t y = 0; y < height; ++y)
            for (std::int32_t x = 0; x < width; ++x)
                for (std::size_t channel = 0; channel < 3; ++channel)
                {
                    float sum = 0.0f;
                    for (std::int32_t at = -radius; at <= radius; ++at)
                        // An index from signed steps, whole and in range before it is widened.
                        // NOLINTNEXTLINE(bugprone-misplaced-widening-cast)
                        sum += kernel[static_cast<std::size_t>(at + radius)] * difference[index(x + at, y) + channel];
                    across[index(x, y) + channel] = sum;
                }

        double worst = 0.0;
        for (std::int32_t y = 0; y < height; ++y)
            for (std::int32_t x = 0; x < width; ++x)
            {
                float pixelWorst = 0.0f;
                for (std::size_t channel = 0; channel < 3; ++channel)
                {
                    float sum = 0.0f;
                    for (std::int32_t at = -radius; at <= radius; ++at)
                        // An index from signed steps, whole and in range before it is widened.
                        // NOLINTNEXTLINE(bugprone-misplaced-widening-cast)
                        sum += kernel[static_cast<std::size_t>(at + radius)] * across[index(x, y + at) + channel];
                    pixelWorst = std::max(pixelWorst, std::abs(sum));
                }
                worst += static_cast<double>(pixelWorst);
            }

        return worst / static_cast<double>(std::size_t{ picture.getWidth() } * picture.getHeight());
    }

    Result<void, std::string> checkAgainst(const std::filesystem::path& out, const std::filesystem::path& against)
    {
        if (against.empty())
            return {};

        // **By what stands there where both do, and by the path each comes to otherwise**: the folder a run writes
        // into is made where the run is hosted, after this is asked, and one not made yet is still where it writes.
        std::error_code ignored;
        const bool both = std::filesystem::exists(out, ignored) && std::filesystem::exists(against, ignored);
        const bool same = both
            ? std::filesystem::equivalent(out, against, ignored)
            : std::filesystem::weakly_canonical(out, ignored) == std::filesystem::weakly_canonical(against, ignored);
        if (!same)
            return {};

        return Err{ std::format(
            "--against={} is where this run writes; name another --out", Files::pathToUnicodeString(against)) };
    }

    ExitStatus compareRuns(const PictureShelf& drawn, const std::filesystem::path& wrote,
        const std::filesystem::path& against, const std::span<const WrittenPicture> pictures)
    {
        if (against.empty())
            return ExitStatus::Passed;

        Debug::getRawStdout() << std::format("{} {} against {}\n", pictures.size(),
            pictures.size() == 1 ? "picture" : "pictures", Files::pathToUnicodeString(against));

        // Asked to compare and given nothing: "nothing moved" would be a pass that compared nothing.
        if (pictures.empty())
        {
            Debug::getRawStdout() << "  this run drew no picture to compare\n";
            return ExitStatus::Failed;
        }

        std::uint32_t moved = 0;
        std::uint32_t unmatched = 0;
        std::uint32_t noisy = 0;
        std::size_t hashed = 0;

        for (const WrittenPicture& picture : pictures)
        {
            const PngImage* const kept = drawn.find(wrote / picture.mFile);
            const Result<PngImage, std::string> reference = readPng(against / picture.mFile);
            const FrameDifference difference = kept != nullptr && reference.isOk()
                ? compareFrames(reference.value(), *kept)
                : FrameDifference{ .mMismatched = true };
            const PictureVerdict verdict = judgePicture(difference, picture.mRule);

            std::string_view note;
            if (verdict == PictureVerdict::WithinDenoiserNoise)
                note = ", within the denoiser's noise on this card";
            else if (verdict == PictureVerdict::Measured && !difference.same())
                note = ", which the hashes judge";

            const std::string said = !reference.isOk() ? "no reference: " + reference.error()
                : kept == nullptr                      ? std::string("not written")
                                                       : describe(difference);
            Debug::getRawStdout() << std::format("  {:<36} {}{}\n", picture.mFile, said, note);

            hashed += picture.mRule == PictureRule::Hashed ? 1 : 0;
            moved += verdict == PictureVerdict::Moved ? 1 : 0;
            unmatched += verdict == PictureVerdict::NoReference ? 1 : 0;
            noisy += verdict == PictureVerdict::WithinDenoiserNoise ? 1 : 0;
        }

        const std::size_t judged = pictures.size() - hashed;
        const std::string_view hashNote = hashed == 0 ? "" : "; the frames are judged by their hashes above";
        const std::string noiseNote
            = noisy == 0 ? std::string() : std::format(", {} within the denoiser's noise on this card", noisy);

        if (moved == 0 && unmatched == 0)
        {
            Debug::getRawStdout() << std::format("  {}{}{}\n",
                noisy == 0 ? "every picture judged here is the same" : "no picture judged here moved", noiseNote,
                hashNote);
            return ExitStatus::Passed;
        }

        Debug::getRawStdout() << std::format("  {} of {} pictures moved, {} had nothing to compare against{}{}\n",
            moved, judged, unmatched, noiseNote, hashNote);

        return unmatched > 0 ? ExitStatus::Failed : ExitStatus::Differed;
    }
}
