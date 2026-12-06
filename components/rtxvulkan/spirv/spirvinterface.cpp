#include "spirvinterface.hpp"

#include <algorithm>
#include <cstddef>
#include <format>
#include <unordered_map>
#include <vector>

#include <spirv/unified1/spirv.hpp>

#include <components/rtx/common/error.hpp>

#include "spirvfile.hpp"

namespace Rtx
{
    namespace
    {
        /// What a module says of one member of a structure: where it starts, and how a matrix in
        /// it is laid out.
        struct MemberFacts
        {
            std::optional<std::uint32_t> mOffset;
            std::uint32_t mMatrixStride = 0;
            bool mRowMajor = false;
        };

        /// What a module says of one id, gathered in one walk: its decorations, and what it is
        /// where it is a type, a constant or a variable.
        struct Facts
        {
            spv::Op mOp = spv::OpNop;

            /// The operands after the result id: a type's own, a constant's value, a variable's
            /// storage class.
            std::span<const std::uint32_t> mOperands;

            /// The type of a variable or a constant, which comes before its result id.
            std::uint32_t mType = 0;

            std::uint32_t mSet = 0;
            std::uint32_t mBinding = 0;
            bool mHasSet = false;
            bool mHasBinding = false;
            bool mBufferBlock = false;

            std::optional<std::uint32_t> mSpecId;
            std::optional<std::uint32_t> mLocation;
            std::optional<std::uint32_t> mArrayStride;

            /// A structure's members, as far as any decoration named them.
            std::vector<MemberFacts> mMembers;
        };

        /// **Keyed, and not a vector by the module's bound**: the declarations name a few hundred of a module's
        /// ids, and the bound counts every id its bodies define too — 19,537 in a module of 14,088 words.
        using IdFacts = std::unordered_map<std::uint32_t, Facts>;

        /// What the module says of `id`, which `owner` reads: refused where it says nothing. An owner,
        /// here and in the helpers below, is the variable or the structure whose layout is being
        /// read, which a refusal names.
        const Facts& factsOf(const IdFacts& ids, const std::uint32_t id, const std::uint32_t owner)
        {
            const auto found = ids.find(id);
            if (found == ids.end())
                throw InputError(std::format("the type %{} of %{} is defined nowhere", id, owner));
            return found->second;
        }

        /// Operand `index` of what `facts` describes, which `owner` reads: refused where the
        /// instruction is shorter than its opcode's.
        std::uint32_t operandOf(const Facts& facts, const std::size_t index, const std::uint32_t owner)
        {
            if (index >= facts.mOperands.size())
                throw InputError(std::format("%{} names a type of opcode {} with no operand {}", owner,
                    static_cast<std::uint32_t>(facts.mOp), index));
            return facts.mOperands[index];
        }

        /// The kind and count of the resource a variable's pointee `type` is, in `storage`.
        ModuleBinding describe(
            const IdFacts& ids, std::uint32_t type, const spv::StorageClass storage, const std::uint32_t variable)
        {
            const auto at = [&](std::uint32_t id) -> const Facts& { return factsOf(ids, id, variable); };

            ModuleBinding binding;
            const Facts* facts = &at(type);
            if (facts->mOp == spv::OpTypeArray)
            {
                binding.mCount = operandOf(at(operandOf(*facts, 1, variable)), 0, variable);
                facts = &at(operandOf(*facts, 0, variable));
            }
            else if (facts->mOp == spv::OpTypeRuntimeArray)
            {
                binding.mCount = 0;
                facts = &at(operandOf(*facts, 0, variable));
            }

            switch (facts->mOp)
            {
                case spv::OpTypeSampler:
                    binding.mKind = DescriptorKind::BareSampler;
                    return binding;
                case spv::OpTypeSampledImage:
                    binding.mKind = DescriptorKind::CombinedImageSampler;
                    return binding;
                case spv::OpTypeAccelerationStructureKHR:
                    binding.mKind = DescriptorKind::AccelerationStructure;
                    return binding;
                case spv::OpTypeImage:
                {
                    // `Dim` is the second operand and `Sampled` the sixth: one where a sampler reads
                    // it, two where it is read and written as storage.
                    const bool buffer = operandOf(*facts, 1, variable) == spv::DimBuffer;
                    const bool storageImage = operandOf(*facts, 5, variable) == 2;
                    if (buffer)
                        binding.mKind
                            = storageImage ? DescriptorKind::StorageTexelBuffer : DescriptorKind::UniformTexelBuffer;
                    else
                        binding.mKind = storageImage ? DescriptorKind::StorageImage : DescriptorKind::SampledImage;
                    return binding;
                }
                case spv::OpTypeStruct:
                    // A `buffer` block is storage, whichever of the two ways a compiler says so.
                    binding.mKind = storage == spv::StorageClassStorageBuffer || facts->mBufferBlock
                        ? DescriptorKind::StorageBuffer
                        : DescriptorKind::UniformBuffer;
                    return binding;
                default:
                    throw InputError(
                        std::format("variable %{} binds a resource of opcode {}, which is no descriptor this reads",
                            variable, static_cast<std::uint32_t>(facts->mOp)));
            }
        }

        /// The bytes of a scalar of `facts`, a number type: refused where it is no whole byte.
        std::uint32_t scalarBytes(const Facts& facts, const std::uint32_t owner)
        {
            const std::uint32_t width = operandOf(facts, 0, owner);
            if (width == 0 || width % 8 != 0)
                throw InputError(std::format("%{} holds a number {} bits wide", owner, width));
            return width / 8;
        }

        /// **A walk down a block's types, a level a step**, for the variable or structure `mOwner` that holds them,
        /// which every refusal names, refused past `sTypeDepthMost`.
        struct TypeWalk
        {
            const IdFacts& mIds;
            std::uint32_t mOwner = 0;
            std::uint32_t mDepth = 0;

            /// The walk a level further down, refused past `sTypeDepthMost`.
            TypeWalk down() const
            {
                if (mDepth >= sTypeDepthMost)
                    throw InputError(
                        std::format("%{} nests its types more than {} levels deep", mOwner, sTypeDepthMost));
                return TypeWalk{ .mIds = mIds, .mOwner = mOwner, .mDepth = mDepth + 1 };
            }

            const Facts& factsOf(const std::uint32_t type) const { return Rtx::factsOf(mIds, type, mOwner); }
        };

        std::uint32_t endOf(const TypeWalk& walk, std::uint32_t structure);

        /// How far into a value of `type` its last byte reads: a member's extent, which is what a block's end is made
        /// of. `member` is the structure's statement of the value where it is a member, which a matrix's stride is
        /// stated in.
        std::uint32_t extentOf(const TypeWalk& walk, const std::uint32_t type, const MemberFacts* member)
        {
            const std::uint32_t owner = walk.mOwner;
            const Facts& facts = walk.factsOf(type);
            switch (facts.mOp)
            {
                case spv::OpTypeInt:
                case spv::OpTypeFloat:
                    return scalarBytes(facts, owner);
                case spv::OpTypeVector:
                    return operandOf(facts, 1, owner) * extentOf(walk.down(), operandOf(facts, 0, owner), nullptr);
                case spv::OpTypeMatrix:
                {
                    if (member == nullptr || member->mMatrixStride == 0)
                        throw InputError(std::format("%{} holds a matrix with no stride", owner));

                    // Strided between columns, or between rows where it is row-major, and the last
                    // of them read whole.
                    const std::uint32_t columns = operandOf(facts, 1, owner);
                    const Facts& column = walk.factsOf(operandOf(facts, 0, owner));
                    const std::uint32_t rows = operandOf(column, 1, owner);
                    const std::uint32_t component = scalarBytes(walk.factsOf(operandOf(column, 0, owner)), owner);
                    const std::uint32_t strided = member->mRowMajor ? rows : columns;
                    const std::uint32_t across = member->mRowMajor ? columns : rows;
                    return (strided - 1) * member->mMatrixStride + across * component;
                }
                case spv::OpTypeArray:
                {
                    if (!facts.mArrayStride.has_value())
                        throw InputError(std::format("%{} holds an array with no stride", owner));
                    const Facts& length = walk.factsOf(operandOf(facts, 1, owner));
                    const std::uint32_t count = operandOf(length, 0, owner);
                    if (count == 0)
                        throw InputError(std::format("%{} holds an array of no elements", owner));
                    return (count - 1) * *facts.mArrayStride
                        + extentOf(walk.down(), operandOf(facts, 0, owner), member);
                }
                case spv::OpTypeStruct:
                    // Its members are a level down, which `endOf` walks to.
                    return endOf(walk, type);
                case spv::OpTypePointer:
                    // A device address, which `buffer_reference` makes a pointer of: eight bytes.
                    if (static_cast<spv::StorageClass>(operandOf(facts, 0, owner))
                        == spv::StorageClassPhysicalStorageBuffer)
                        return 8;
                    break;
                default:
                    break;
            }
            throw InputError(std::format("%{} holds a member of opcode {}, whose size this does not read", owner,
                static_cast<std::uint32_t>(facts.mOp)));
        }

        /// Where the last member of `structure` ends, in bytes from its start.
        std::uint32_t endOf(const TypeWalk& walk, const std::uint32_t structure)
        {
            const Facts& facts = walk.factsOf(structure);
            std::uint32_t end = 0;
            for (std::size_t at = 0; at < facts.mOperands.size(); ++at)
            {
                const MemberFacts* const member = at < facts.mMembers.size() ? &facts.mMembers[at] : nullptr;
                if (member == nullptr || !member->mOffset.has_value())
                    throw InputError(
                        std::format("%{} holds member {} of %{} at no offset", walk.mOwner, at, structure));
                end = std::max(end, *member->mOffset + extentOf(walk.down(), facts.mOperands[at], member));
            }
            return end;
        }

        /// The alignment C++ gives a value of `type`: its widest scalar's bytes, eight for a device
        /// address — what a structure's size is rounded up to.
        std::uint32_t alignmentOf(const TypeWalk& walk, const std::uint32_t type)
        {
            const Facts& facts = walk.factsOf(type);
            switch (facts.mOp)
            {
                case spv::OpTypeInt:
                case spv::OpTypeFloat:
                    return scalarBytes(facts, walk.mOwner);
                case spv::OpTypeVector:
                case spv::OpTypeMatrix:
                case spv::OpTypeArray:
                case spv::OpTypeRuntimeArray:
                    return alignmentOf(walk.down(), operandOf(facts, 0, walk.mOwner));
                case spv::OpTypeStruct:
                {
                    std::uint32_t widest = 1;
                    for (const std::uint32_t member : facts.mOperands)
                        widest = std::max(widest, alignmentOf(walk.down(), member));
                    return widest;
                }
                case spv::OpTypePointer:
                    return 8;
                default:
                    throw InputError(std::format("%{} holds a member of opcode {}, whose alignment this does not read",
                        walk.mOwner, static_cast<std::uint32_t>(facts.mOp)));
            }
        }

        /// How far into a value of `type` C++ takes it to reach: `extentOf`, with a structure rounded
        /// up to its alignment, as `sizeof` rounds it, and the last element of an array such a
        /// structure. A member of the structure the walk is for, which `member` states.
        std::uint32_t mirroredExtentOf(const TypeWalk& walk, const std::uint32_t type, const MemberFacts* member)
        {
            const std::uint32_t structure = walk.mOwner;
            const Facts& facts = walk.factsOf(type);
            if (facts.mOp == spv::OpTypeStruct)
            {
                const std::uint32_t alignment = alignmentOf(walk, type);
                return (endOf(walk, type) + alignment - 1) / alignment * alignment;
            }
            if (facts.mOp == spv::OpTypeArray && facts.mArrayStride.has_value())
            {
                const std::uint32_t count = operandOf(walk.factsOf(operandOf(facts, 1, structure)), 0, structure);
                if (count > 0)
                    return (count - 1) * *facts.mArrayStride
                        + mirroredExtentOf(walk.down(), operandOf(facts, 0, structure), member);
            }
            return extentOf(walk, type, member);
        }

        /// Refuses the one layout scalar GLSL and C++ part on: a structure whose size is no multiple of its alignment,
        /// which `sizeof` rounds up, so C++ puts the next member inside that rounding where the module packs it. Every
        /// structure the module lays out, not only the ones a binding names, since a table a device address reaches is
        /// laid out the same way and held to its C++ by nothing else.
        void requireMirrorable(const IdFacts& ids, const std::uint32_t type)
        {
            const Facts& facts = factsOf(ids, type, type);
            if (facts.mOp == spv::OpTypeStruct)
            {
                // A structure with a member at no offset is laid out by nobody, and C++ mirrors none.
                if (facts.mMembers.size() < facts.mOperands.size()
                    || std::ranges::any_of(facts.mMembers, [](const MemberFacts& m) { return !m.mOffset.has_value(); }))
                    return;
                for (std::size_t at = 0; at + 1 < facts.mOperands.size(); ++at)
                {
                    const std::uint32_t reach = *facts.mMembers[at].mOffset
                        + mirroredExtentOf(
                            TypeWalk{ .mIds = ids, .mOwner = type }, facts.mOperands[at], &facts.mMembers[at]);
                    if (*facts.mMembers[at + 1].mOffset < reach)
                        throw InputError(std::format(
                            "member {} of %{} starts at {}, inside the {} bytes C++ gives member {} before it: "
                            "a structure whose size is no multiple of its alignment, which `sizeof` rounds up",
                            at + 1, type, *facts.mMembers[at + 1].mOffset, reach - *facts.mMembers[at].mOffset, at));
                }
                return;
            }
            if ((facts.mOp == spv::OpTypeArray || facts.mOp == spv::OpTypeRuntimeArray)
                && facts.mArrayStride.has_value())
            {
                const std::uint32_t element = operandOf(facts, 0, type);
                if (factsOf(ids, element, type).mOp != spv::OpTypeStruct)
                    return;
                const std::uint32_t mirrored
                    = mirroredExtentOf(TypeWalk{ .mIds = ids, .mOwner = type }, element, nullptr);
                if (*facts.mArrayStride < mirrored)
                    throw InputError(std::format(
                        "array %{} is strided by {}, short of the {} C++ strides its structure %{} by: a structure "
                        "whose size is no multiple of its alignment, which `sizeof` rounds up",
                        type, *facts.mArrayStride, mirrored, element));
            }
        }

        /// The 32-bit components an input of `type` reads at its location.
        std::uint32_t componentsOf(const IdFacts& ids, const std::uint32_t type, const std::uint32_t variable)
        {
            const Facts& facts = factsOf(ids, type, variable);
            const auto scalar = [&](const Facts& number) {
                if ((number.mOp != spv::OpTypeInt && number.mOp != spv::OpTypeFloat)
                    || scalarBytes(number, variable) != 4)
                    throw InputError(
                        std::format("input %{} is of a type that is no 32-bit number or vector of them", variable));
            };
            if (facts.mOp == spv::OpTypeVector)
            {
                scalar(factsOf(ids, operandOf(facts, 0, variable), variable));
                return operandOf(facts, 1, variable);
            }
            scalar(facts);
            return 1;
        }

        /// What specializes the constant `id`, of `facts`.
        SpecKind specKindOf(const IdFacts& ids, const std::uint32_t id, const Facts& facts)
        {
            if (facts.mOp == spv::OpSpecConstantTrue || facts.mOp == spv::OpSpecConstantFalse)
                return SpecKind::Bool;
            if (facts.mOp == spv::OpSpecConstant)
            {
                const Facts& type = factsOf(ids, facts.mType, id);
                if ((type.mOp == spv::OpTypeInt || type.mOp == spv::OpTypeFloat) && scalarBytes(type, id) == 4)
                    return SpecKind::Word;
            }
            throw InputError(
                std::format("specialization constant %{} is of opcode {} or of a type that is no 32-bit number", id,
                    static_cast<std::uint32_t>(facts.mOp)));
        }
    }

    ModuleInterface readInterface(const std::span<const std::uint32_t> module)
    {
        IdFacts ids;
        std::vector<std::uint32_t> variables;
        std::vector<std::uint32_t> laidOut;
        std::vector<std::uint32_t> specialized;
        std::vector<std::uint32_t> memberDecorated;
        forEachDeclaration(module, [&](const Instruction& instruction) {
            const spv::Op op = instruction.getOp();
            switch (op)
            {
                case spv::OpDecorate:
                {
                    const std::uint32_t id = instruction.operand(0);
                    Facts& target = ids[id];
                    switch (static_cast<spv::Decoration>(instruction.operand(1)))
                    {
                        case spv::DecorationDescriptorSet:
                            target.mSet = instruction.operand(2);
                            target.mHasSet = true;
                            break;
                        case spv::DecorationBinding:
                            target.mBinding = instruction.operand(2);
                            target.mHasBinding = true;
                            break;
                        case spv::DecorationSpecId:
                            target.mSpecId = instruction.operand(2);
                            specialized.push_back(id);
                            break;
                        case spv::DecorationLocation:
                            target.mLocation = instruction.operand(2);
                            break;
                        case spv::DecorationArrayStride:
                            target.mArrayStride = instruction.operand(2);
                            break;
                        case spv::DecorationBufferBlock:
                            target.mBufferBlock = true;
                            break;
                        default:
                            break;
                    }
                    break;
                }
                case spv::OpMemberDecorate:
                {
                    const std::uint32_t id = instruction.operand(0);
                    const std::uint32_t index = instruction.operand(1);
                    const auto decoration = static_cast<spv::Decoration>(instruction.operand(2));

                    // The structure is declared after its decorations (SPIR-V 2.4), so its own count holds the
                    // index once the walk is over, and the module's size bounds what is kept until then: a
                    // structure has a word a member.
                    if (index >= module.size())
                        throw InputError(
                            std::format("the instruction at word {} decorates member {} of a module of {} words",
                                instruction.getAt(), index, module.size()));
                    std::vector<MemberFacts>& members = ids[id].mMembers;
                    if (members.empty())
                        memberDecorated.push_back(id);
                    if (members.size() <= index)
                        members.resize(index + std::size_t{ 1 });
                    MemberFacts& member = members[index];
                    switch (decoration)
                    {
                        case spv::DecorationOffset:
                            member.mOffset = instruction.operand(3);
                            break;
                        case spv::DecorationMatrixStride:
                            member.mMatrixStride = instruction.operand(3);
                            break;
                        case spv::DecorationRowMajor:
                            member.mRowMajor = true;
                            break;
                        default:
                            break;
                    }
                    break;
                }
                case spv::OpTypeInt:
                case spv::OpTypeFloat:
                case spv::OpTypeVector:
                case spv::OpTypeMatrix:
                case spv::OpTypeSampler:
                case spv::OpTypeImage:
                case spv::OpTypeSampledImage:
                case spv::OpTypeArray:
                case spv::OpTypeRuntimeArray:
                case spv::OpTypeStruct:
                case spv::OpTypePointer:
                case spv::OpTypeAccelerationStructureKHR:
                {
                    const std::uint32_t id = instruction.operand(0);
                    Facts& type = ids[id];
                    type.mOp = op;
                    type.mOperands = instruction.operandsFrom(1);
                    if (op == spv::OpTypeStruct || op == spv::OpTypeArray || op == spv::OpTypeRuntimeArray)
                        laidOut.push_back(id);
                    break;
                }
                case spv::OpConstant:
                case spv::OpSpecConstant:
                case spv::OpSpecConstantTrue:
                case spv::OpSpecConstantFalse:
                case spv::OpVariable:
                {
                    const std::uint32_t id = instruction.operand(1);
                    Facts& value = ids[id];
                    value.mOp = op;
                    value.mType = instruction.operand(0);
                    value.mOperands = instruction.operandsFrom(2);
                    if (op == spv::OpVariable)
                        variables.push_back(id);
                    break;
                }
                default:
                    break;
            }
        });

        // **A member is one of its structure's own**: a decoration of a member the structure does not declare, or of
        // an id that is no structure, is a module no compiler wrote, where it was kept and read by nobody.
        for (const std::uint32_t id : memberDecorated)
        {
            const Facts& facts = ids.at(id);
            if (facts.mOp != spv::OpTypeStruct)
                throw InputError(std::format("%{} has a member decorated and is no structure", id));
            if (facts.mMembers.size() > facts.mOperands.size())
                throw InputError(std::format("member {} of %{} is decorated, and the structure has {} members",
                    facts.mMembers.size() - 1, id, facts.mOperands.size()));
        }

        for (const std::uint32_t type : laidOut)
            requireMirrorable(ids, type);

        ModuleInterface interface;
        for (const std::uint32_t id : specialized)
            interface.mSpecConstants.push_back(
                ModuleSpecConstant{ .mId = *ids.at(id).mSpecId, .mKind = specKindOf(ids, id, ids.at(id)) });

        for (const std::uint32_t variable : variables)
        {
            const Facts& facts = ids.at(variable);
            const Facts& pointer = factsOf(ids, facts.mType, variable);
            if (pointer.mOp != spv::OpTypePointer)
                throw InputError(std::format("variable %{} is typed by no pointer", variable));
            const auto storage = static_cast<spv::StorageClass>(operandOf(pointer, 0, variable));
            const std::uint32_t pointee = operandOf(pointer, 1, variable);

            if (storage == spv::StorageClassPushConstant)
            {
                const std::uint32_t end = endOf(TypeWalk{ .mIds = ids, .mOwner = variable }, pointee);
                interface.mPushEnd = std::max(interface.mPushEnd.value_or(0), end);
            }
            else if (storage == spv::StorageClassInput && facts.mLocation.has_value())
                interface.mInputs.push_back(
                    ModuleInput{ .mLocation = *facts.mLocation, .mComponents = componentsOf(ids, pointee, variable) });
            else if (facts.mHasSet && facts.mHasBinding)
            {
                ModuleBinding binding = describe(ids, pointee, storage, variable);
                binding.mSet = facts.mSet;
                binding.mBinding = facts.mBinding;
                interface.mBindings.push_back(binding);
            }
        }
        return interface;
    }
}
