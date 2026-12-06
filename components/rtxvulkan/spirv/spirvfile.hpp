#pragma once

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <span>
#include <string>
#include <vector>

#include <spirv/unified1/spirv.hpp>

#include <components/rtx/common/error.hpp>

namespace Rtx
{
    /// The words of the SPIR-V module at `path`, checked for being whole words and for beginning
    /// with the magic number: the one reader, for the modules the harness and the tests load and for
    /// the build's tool (`openmw-rtx-build`) alike.
    ///
    /// @throws InputError naming `path` where it cannot be read or is not a module.
    std::vector<std::uint32_t> readSpirv(const std::filesystem::path& path);

    /// `path` as UTF-8, as `Files::pathToUnicodeString` spells it: this library links nothing of the
    /// engine's, because every shader waits for the tool built from it.
    std::string spelledPath(const std::filesystem::path& path);

    /// The words a module's header takes, ahead of its first instruction.
    inline constexpr std::size_t sSpirvHeaderWords = 5;

    /// One instruction of a module, as `walkInstructions` hands it. **`operand` never reads outside the instruction**:
    /// the accessors are the only way to its words, so an instruction shorter than its opcode's is refused where it
    /// is read and never read past.
    class Instruction
    {
    public:
        /// @param at the word of the module the instruction starts at.
        /// @param operands every word after the one holding the opcode and the count, which outlive this.
        constexpr Instruction(const spv::Op op, const std::size_t at, const std::span<const std::uint32_t> operands)
            : mOp(op)
            , mAt(at)
            , mOperands(operands)
        {
        }

        constexpr spv::Op getOp() const { return mOp; }

        /// The word of the module it starts at.
        constexpr std::size_t getAt() const { return mAt; }

        constexpr std::size_t getOperandCount() const { return mOperands.size(); }

        /// @throws InputError naming the word it stands at and its opcode where `index` is past the instruction.
        std::uint32_t operand(std::size_t index) const;

        /// The operands from `first` on; none where the instruction has no more.
        constexpr std::span<const std::uint32_t> operandsFrom(const std::size_t first) const
        {
            return mOperands.subspan(std::min(first, mOperands.size()));
        }

    private:
        spv::Op mOp;
        std::size_t mAt;
        std::span<const std::uint32_t> mOperands;
    };

    /// Hands `visit` each instruction of `module` after its header, in order, while `visit` answers
    /// true. The one walk of a module's words, for what it states of its interface and for its pinning alike.
    ///
    /// @throws InputError for words that are no module in this machine's byte order, and for an
    ///         instruction that runs past the module.
    template <std::predicate<const Instruction&> Visit>
    void walkInstructions(const std::span<const std::uint32_t> module, Visit&& visit)
    {
        if (module.size() < sSpirvHeaderWords || module[0] != spv::MagicNumber)
            throw InputError("not a SPIR-V module in this machine's byte order");

        for (std::size_t at = sSpirvHeaderWords; at < module.size();)
        {
            const std::uint32_t count = module[at] >> spv::WordCountShift;
            if (count == 0 || at + count > module.size())
                throw InputError(std::format("the instruction at word {} runs past the module", at));

            if (!visit(Instruction(
                    static_cast<spv::Op>(module[at] & spv::OpCodeMask), at, module.subspan(at + 1, count - 1))))
                return;
            at += count;
        }
    }

    /// Every instruction, as `walkInstructions` hands them.
    template <std::invocable<const Instruction&> Visit>
    void forEachInstruction(const std::span<const std::uint32_t> module, Visit&& visit)
    {
        walkInstructions(module, [&](const Instruction& instruction) {
            visit(instruction);
            return true;
        });
    }

    /// The instructions ahead of the module's first function: its capabilities, decorations, types,
    /// constants and global variables, which the logical layout puts before any function (SPIR-V
    /// 2.4), and none of the bodies.
    template <std::invocable<const Instruction&> Visit>
    void forEachDeclaration(const std::span<const std::uint32_t> module, Visit&& visit)
    {
        walkInstructions(module, [&](const Instruction& instruction) {
            if (instruction.getOp() == spv::OpFunction)
                return false;
            visit(instruction);
            return true;
        });
    }
}
