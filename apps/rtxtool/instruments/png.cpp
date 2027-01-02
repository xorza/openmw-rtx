#include "png.hpp"

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <ios>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <osg/GL>
#include <osg/Image>
#include <osg/ref_ptr>
#include <osgDB/Options>
#include <osgDB/ReaderWriter>
#include <osgDB/Registry>
#include <zlib.h>

#include <components/crashcatcher/crash.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/renderer/frameimage.hpp>

#include "reportfile.hpp"

namespace RtxTool {
namespace {
void appendBigEndian(std::string& bytes, const std::uint32_t value) {
    for (std::int32_t shift = 24; shift >= 0; shift -= 8) {
        bytes += static_cast<char>((value >> shift) & 0xffu);
    }
}

/// A PNG's `iTXt` chunk saying `text` under `keyword`: uncompressed, and no language, so the
/// text is UTF-8 and read as written. The CRC covers the type and the data, not the length.
std::string textChunk(const std::string_view keyword, const std::string_view text) {
    std::string body = "iTXt";
    body += keyword;
    body += std::string_view("\0\0\0\0\0", 5);
    body += text;

    std::string chunk;
    appendBigEndian(chunk, static_cast<std::uint32_t>(body.size() - 4));
    chunk += body;
    appendBigEndian(
        chunk,
        static_cast<std::uint32_t>(
            crc32(crc32(0L, nullptr, 0), reinterpret_cast<const Bytef*>(body.data()), static_cast<uInt>(body.size()))
        )
    );
    return chunk;
}

/// `image` as a PNG at `path`, with `description` as its text where there is one.
Result<void, std::string> writeImage(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    const osg::Image& image,
    const std::string_view description
) {
    // zlib's fastest level: a 1080p frame in 60 ms against 260 at the plugin's default, for a
    // file a fifth larger — and a run that keeps every frame writes hundreds of them.
    const osg::ref_ptr<osgDB::Options> options = new osgDB::Options("PNG_COMPRESSION 1");

    // Encoded in memory and written by `writeReport`: the plugin's own file stream is never checked, so a
    // full disk left half a picture that a run said it wrote. The text chunk goes before `IEND` (the last
    // twelve bytes), because OSG's plugin writes none and a decoder reads nothing after it.
    osgDB::ReaderWriter* const png = osgDB::Registry::instance()->getReaderWriterForExtension("png");
    if (png == nullptr) {
        return Err{ "cannot write " + Files::pathToUnicodeString(path) + ": no PNG plugin" };
    }

    std::ostringstream encoded(std::ios::binary);
    if (!png->writeImage(image, encoded, options.get()).success()) {
        return Err{ "cannot write " + Files::pathToUnicodeString(path) };
    }

    std::string bytes = std::move(encoded).str();
    if (!description.empty()) {
        constexpr std::size_t endChunk = 12;
        Crash::contract(
            bytes.size() > endChunk && bytes.compare(bytes.size() - 8, 4, "IEND") == 0,
            "the PNG plugin wrote a file that does not end in IEND"
        );
        bytes.insert(bytes.size() - endChunk, textChunk("Description", description));
    }

    return writeReport(disk, path, bytes);
}
} // namespace

PngImage::PngImage(const std::uint32_t width, const std::uint32_t height, std::vector<std::uint16_t> samples)
    : mWidth(width)
    , mHeight(height)
    , mSamples(std::move(samples)) {
    assert(mSamples.size() == std::size_t{ mWidth } * mHeight * 4 && "a picture of another size than it says");
}

Result<void, std::string> writePng(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    std::uint32_t width,
    std::uint32_t height,
    std::span<const std::uint8_t> pixels,
    const std::string_view description
) {
    // The one conversion of a traced picture to OpenSceneGraph's rows, at its own size.
    const osg::ref_ptr<osg::Image> image = Rtx::frameImage(
        Rtx::TracedFrame{ .mWidth = width, .mHeight = height, .mPixels = pixels }, static_cast<std::int32_t>(width),
        static_cast<std::int32_t>(height), Rtx::RowOrder::BottomFirst
    );
    Crash::contract(image != nullptr, "a picture written from fewer pixels than its size");
    return writeImage(disk, path, *image, description);
}

Result<void, std::string> writePng(
    Disk::FileSystem& disk,
    const std::filesystem::path& path,
    const std::uint32_t width,
    const std::uint32_t height,
    const std::span<const std::uint16_t> samples,
    const std::string_view description
) {
    const std::size_t row = std::size_t{ width } * 4;
    Crash::contract(
        width > 0 && height > 0 && samples.size() >= row * height, "a picture written from fewer samples than its size"
    );

    // OSG's rows start at the bottom, as `frameImage` turns an eight-bit picture's.
    const osg::ref_ptr<osg::Image> image = new osg::Image;
    image->allocateImage(
        static_cast<std::int32_t>(width), static_cast<std::int32_t>(height), 1, GL_RGBA, GL_UNSIGNED_SHORT
    );
    for (std::uint32_t y = 0; y < height; ++y) {
        std::memcpy(
            image->data(0, static_cast<std::uint32_t>(static_cast<std::int32_t>(height - 1 - y))),
            samples.data() + row * y, row * sizeof(std::uint16_t)
        );
    }
    return writeImage(disk, path, *image, description);
}

Result<PngImage, std::string> readPng(Disk::FileSystem& disk, const std::filesystem::path& path) {
    std::string bytes;
    if (const Result<void, Platform::IoError> read = disk.readWhole(path, bytes, Platform::sUnbounded); !read.isOk()) {
        return Err{ Files::pathToUnicodeString(path)
            + (read.error().mFailure == Platform::IoFailure::NotFound
                    ? " is missing"
                    : " could not be read: " + read.error().mCode.message()) };
    }

    osgDB::ReaderWriter* const png = osgDB::Registry::instance()->getReaderWriterForExtension("png");
    if (png == nullptr) {
        return Err{ "cannot read " + Files::pathToUnicodeString(path) + ": no PNG plugin" };
    }
    std::istringstream encoded(std::move(bytes), std::ios::binary);
    const osg::ref_ptr<osg::Image> image = png->readImage(encoded).getImage();
    if (image == nullptr || image->s() <= 0 || image->t() <= 0) {
        return Err{ Files::pathToUnicodeString(path) + " does not decode" };
    }

    const std::int32_t channels = image->getPixelFormat() == GL_RGBA ? 4 : image->getPixelFormat() == GL_RGB ? 3 : 0;
    const GLenum type = image->getDataType();
    if ((type != GL_UNSIGNED_BYTE && type != GL_UNSIGNED_SHORT) || channels == 0) {
        return Err{ Files::pathToUnicodeString(path) + " is not eight- or sixteen-bit RGB or RGBA" };
    }

    const auto width = static_cast<std::uint32_t>(image->s());
    const auto height = static_cast<std::uint32_t>(image->t());
    std::vector<std::uint16_t> samples(std::size_t{ width } * height * 4);

    // Back the way `writePng` sent them: OSG's first row is the bottom one.
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint8_t* row = image->data(0, static_cast<std::uint32_t>(static_cast<std::int32_t>(height - 1 - y)));
        std::uint16_t* into = samples.data() + std::size_t{ y } * width * 4;

        for (std::uint32_t x = 0; x < width; ++x) {
            for (std::int32_t channel = 0; channel < 4; ++channel) {
                const std::size_t from
                    = std::size_t{ x } * static_cast<std::size_t>(channels) + static_cast<std::size_t>(channel);
                std::uint16_t sample = 65535;
                if (channel < channels && type == GL_UNSIGNED_BYTE) {
                    sample = static_cast<std::uint16_t>(row[from] * sSamplesPerLevel);
                } else if (channel < channels) {
                    std::memcpy(&sample, row + from * sizeof(std::uint16_t), sizeof(std::uint16_t));
                }
                into[std::size_t{ x } * 4 + static_cast<std::size_t>(channel)] = sample;
            }
        }
    }

    return PngImage(width, height, std::move(samples));
}
} // namespace RtxTool
