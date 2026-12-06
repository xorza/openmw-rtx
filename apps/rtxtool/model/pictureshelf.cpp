#include "pictureshelf.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace RtxTool
{
    void PictureShelf::keep(const std::filesystem::path& file, const std::uint32_t width, const std::uint32_t height,
        const std::span<const std::uint8_t> pixels)
    {
        std::vector<std::uint16_t> samples(pixels.size());
        for (std::size_t at = 0; at < pixels.size(); ++at)
            samples[at] = static_cast<std::uint16_t>(pixels[at] * sSamplesPerLevel);
        mPictures.insert_or_assign(file, PngImage(width, height, std::move(samples)));
    }

    void PictureShelf::keep(const std::filesystem::path& file, const std::uint32_t width, const std::uint32_t height,
        const std::span<const std::uint16_t> samples)
    {
        mPictures.insert_or_assign(file, PngImage(width, height, { samples.begin(), samples.end() }));
    }

    const PngImage* PictureShelf::find(const std::filesystem::path& file) const
    {
        const auto found = mPictures.find(file);
        return found == mPictures.end() ? nullptr : &found->second;
    }
}
