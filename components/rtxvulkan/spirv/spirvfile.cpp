#include "spirvfile.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <string>

#include <spirv/unified1/spirv.hpp>

#include <components/misc/bytebuffer.hpp>
#include <components/platform/wholefile.hpp>
#include <components/rtx/common/error.hpp>

namespace Rtx
{
std::uint32_t Instruction::operand(const std::size_t index) const {
    if (index >= mOperands.size()) {
        throw InputError(
            std::format(
                "the instruction at word {}, of opcode {}, has {} operands and none at {}", mAt,
                static_cast<std::uint32_t>(mOp), mOperands.size(), index
            )
        );
    }
    return mOperands[index];
}

std::string spelledPath(const std::filesystem::path& path) {
    const std::u8string spelled = path.u8string();
    return std::string(spelled.begin(), spelled.end());
}

std::vector<std::uint32_t> readSpirv(const std::filesystem::path& path) {
    Misc::ByteBuffer bytes;
    if (const Result<void, Platform::IoError> read = Platform::readWhole(path, bytes, Platform::sUnbounded);
        !read.isOk()) {
        throw InputError("cannot read " + spelledPath(path) + ": " + read.error().mCode.message());
    }

    if (bytes.empty() || bytes.size() % 4 != 0) {
        throw InputError(
            spelledPath(path) + " is " + std::to_string(bytes.size())
            + " bytes, which is not a whole number of SPIR-V words"
        );
    }

    std::vector<std::uint32_t> words(bytes.size() / 4);
    std::memcpy(words.data(), bytes.data(), bytes.size());

    if (words.front() != spv::MagicNumber) {
        throw InputError(spelledPath(path) + " does not begin with the SPIR-V magic number");
    }

    return words;
}
} // namespace Rtx
