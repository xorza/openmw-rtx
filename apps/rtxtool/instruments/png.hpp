#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <components/common/language/result.hpp>

namespace Disk {
class FileSystem;
}

namespace RtxTool {
/// Writes tightly packed 8-bit RGBA, top row first, as a PNG. The renderer writes row zero at
/// the top and OSG's images start at the bottom, so this flips on the way through. Says why where
/// the file could not be written.
///
/// `description`, where it is not empty, travels inside the file as its `Description`, UTF-8
/// in an `iTXt` chunk: what an image viewer's properties and `exiftool` show, so a picture
/// carries what it is of wherever it is copied.
Result<void, std::string> writePng(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    std::uint32_t width,
    std::uint32_t height,
    std::span<const std::uint8_t> pixels,
    std::string_view description = {}
);

/// Writes tightly packed RGBA at sixteen bits a channel, top row first, as a sixteen-bit PNG, and otherwise as
/// the eight-bit `writePng`: what a mean of pictures is written as, since rounding it to a byte moves a measure
/// of noise by up to half a level a pixel.
Result<void, std::string> writePng(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    std::uint32_t width,
    std::uint32_t height,
    std::span<const std::uint16_t> samples,
    std::string_view description = {}
);

/// A picture read back, of either depth: tightly packed RGBA, top row first, every channel on
/// the sixteen-bit scale. **An eight-bit level `v` reads as `257 v`**, which maps nought to 255
/// onto nought to 65535 exactly, so a picture and a mean of pictures compare on one scale.
///
/// **Four samples a pixel, `width × height` of them**, held by the one constructor, so a reader indexes by the
/// sides and never asks the length. A picture of no pixels is one: what a file that was not there compares as.
class PngImage {
public:
    PngImage(std::uint32_t width, std::uint32_t height, std::vector<std::uint16_t> samples);

    std::uint32_t getWidth() const { return mWidth; }

    std::uint32_t getHeight() const { return mHeight; }

    std::span<const std::uint16_t> getSamples() const { return mSamples; }

    /// The samples to write over, never more or fewer of them.
    std::span<std::uint16_t> getSamples() { return mSamples; }

private:
    std::uint32_t mWidth;
    std::uint32_t mHeight;
    std::vector<std::uint16_t> mSamples;
};

/// What one eight-bit level is on `PngImage`'s scale.
inline constexpr std::uint32_t sSamplesPerLevel = 257;

/// Reads a PNG back into that layout, or says why it could not: the file is missing, does not
/// decode, or is not eight- or sixteen-bit colour — what a caller comparing two runs reports
/// rather than throws over.
Result<PngImage, std::string> readPng(Disk::FileSystem& disk, const std::filesystem::path& path);
} // namespace RtxTool
