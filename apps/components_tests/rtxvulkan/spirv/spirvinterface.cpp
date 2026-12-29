#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <spirv/unified1/spirv.hpp>

#include <components/files/conversion.hpp>
#include <components/rtx/common/error.hpp>
#include <components/rtx/shaders/gbuffer.h>
#include <components/rtx/shaders/storageformat.h>
#include <components/rtxvulkan/device/bringup/formats.hpp>
#include <components/rtxvulkan/device/bringup/requirements.hpp>
#include <components/rtxvulkan/device/memory/referencealignment.hpp>
#include <components/rtxvulkan/shaders/shared/counts.h>
#include <components/rtxvulkan/shaders/shared/gui.h>
#include <components/rtxvulkan/shaders/shared/sets.h>
#include <components/rtxvulkan/shaders/shared/shadow.h>
#include <components/rtxvulkan/shaders/shared/temporallayer.h>
#include <components/rtxvulkan/shaders/shared/tone.h>
#include <components/rtxvulkan/spirv/spirvfile.hpp>
#include <components/rtxvulkan/spirv/spirvinterface.hpp>

namespace Rtx
{
    namespace
    {
        ModuleInterface interfaceOf(const char* module, const char* directory = OPENMW_RTX_SHADER_DIR)
        {
            return readInterface(readSpirv(std::filesystem::path(directory) / module));
        }

        std::vector<ModuleBinding> bindingsOf(const char* module)
        {
            return interfaceOf(module).mBindings;
        }

        /// Calls `visit` with the name and the words of every module the build ships, which are some.
        template <std::invocable<const std::string&, const std::vector<std::uint32_t>&> Visit>
        void forEachShippedModule(Visit&& visit)
        {
            std::size_t modules = 0;
            for (const std::filesystem::directory_entry& entry :
                std::filesystem::directory_iterator(OPENMW_RTX_SHADER_DIR))
            {
                if (entry.path().extension() != ".spv")
                    continue;
                ++modules;
                visit(Files::pathToUnicodeString(entry.path().filename()), readSpirv(entry.path()));
            }
            EXPECT_GT(modules, 0u) << "no module in " << OPENMW_RTX_SHADER_DIR;
        }

        /// **A module's bindings are read as its GLSL declares them**: the pane filter's seven images
        /// in its pass's set, one each, read and written as storage — and nothing else in that set
        /// but the census, where the build counts.
        TEST(RtxSpirvInterfaceTest, thePaneFiltersSevenStorageImagesAreReadOffItsModule)
        {
            std::vector<ModuleBinding> pass;
            for (const ModuleBinding& bound : bindingsOf("pane.comp.spv"))
                if (bound.mSet == Shaders::SET_PASS && bound.mBinding != Shaders::BIND_CENSUS)
                    pass.push_back(bound);
            std::ranges::sort(pass, {}, &ModuleBinding::mBinding);

            ASSERT_EQ(pass.size(), std::size_t{ Shaders::TEMPORAL_LAYER_BINDINGS });
            for (std::uint32_t at = 0; at < Shaders::TEMPORAL_LAYER_BINDINGS; ++at)
                EXPECT_EQ(pass[at],
                    (ModuleBinding{ .mSet = Shaders::SET_PASS,
                        .mBinding = at,
                        .mKind = DescriptorKind::StorageImage,
                        .mCount = 1 }))
                    << "binding " << at;
        }

        /// **No module starts a ray query at more places than its ceiling**, counted in every module the build ships
        /// once the optimizer has inlined it. AMD's Windows compiler writes a whole software traversal at each, and a
        /// stage that held fifty did not compile in 52 GB
        /// (`docs/research/2026-10-19-amd-windows-trace-compile-memory.md`). Read here, a site too many fails on
        /// every runner and not only on an AMD card.
        ///
        /// **One a module, and the few small launches at what they hold**, which only falls: each compiles in
        /// milliseconds, since the cost of a site is the code inlined around it. **And the stages at a site a phase**:
        /// the trace's water walk apart from its peel, each layer's light apart from the layers' peel, and the media's
        /// eye, its column, its water's walk and its leg's march. The bounce's ray and its landing's visit
        /// are stages of their own, at one each.
        TEST(RtxSpirvInterfaceTest, noModuleStartsARayQueryAtMorePlacesThanItsCeiling)
        {
            constexpr std::array<std::pair<std::string_view, std::size_t>, 6> sHeld{ {
                { "media.comp.spv", 4 },
                { "panes.comp.spv", 2 },
                { "visibility.comp.spv", 2 },
                { "fogdepth.comp.spv", 2 },
                { "fogscatter.comp.spv", 4 },
                { "spritecomposite.rgen.spv", 3 },
            } };

            std::vector<std::string> found;
            forEachShippedModule([&](const std::string& name, const std::vector<std::uint32_t>& words) {
                std::size_t sites = 0;
                for (std::size_t at = 5; at < words.size(); at += words[at] >> 16)
                {
                    ASSERT_GT(words[at] >> 16, 0u) << "an instruction of no length";
                    if ((words[at] & 0xffffu) == spv::OpRayQueryInitializeKHR)
                        ++sites;
                }

                std::size_t ceiling = 1;
                for (const auto& [module, held] : sHeld)
                    if (name == module)
                        ceiling = held;
                if (sites > ceiling)
                    found.push_back(name + ": " + std::to_string(sites) + " over " + std::to_string(ceiling));
            });

            for (const std::string& module : found)
                ADD_FAILURE() << module << " places that start a ray query";
        }

        /// The words of one instruction, `op` over `operands`, for a module written by hand.
        std::vector<std::uint32_t> instruction(const spv::Op op, std::vector<std::uint32_t> operands)
        {
            operands.insert(operands.begin(), (static_cast<std::uint32_t>(operands.size() + 1) << 16) | op);
            return operands;
        }

        /// A module's specialization constants set, a word by each one's `SpecId`.
        using Specialization = std::map<std::uint32_t, std::uint32_t>;

        /// What the `OpSpecConstantOp` `read` comes to over `values`, a module's constants by id, or nothing where it
        /// takes a constant of no known value or an operation no shared array's length is worked out by.
        std::optional<std::uint32_t> workedOut(
            const Instruction& read, const std::span<const std::optional<std::uint32_t>> values)
        {
            const auto op = static_cast<spv::Op>(read.operand(2));
            const std::optional<std::uint32_t> first = values[read.operand(3)];
            if (!first.has_value() || read.getOperandCount() < 5)
                return std::nullopt;
            if (op == spv::OpSelect)
                return values[read.operand(*first != 0 ? 4 : 5)];

            const std::optional<std::uint32_t> second = values[read.operand(4)];
            if (!second.has_value())
                return std::nullopt;
            switch (op)
            {
                case spv::OpIAdd:
                    return *first + *second;
                case spv::OpIMul:
                    return *first * *second;
                case spv::OpShiftLeftLogical:
                    return *first << *second;
                case spv::OpIEqual:
                    return *first == *second ? 1u : 0u;
                default:
                    return std::nullopt;
            }
        }

        /// The bytes of `words`' variables in workgroup storage as `set` specializes them: a scalar four bytes, a
        /// vector its components and an array its length of them, the length worked out where a specialization
        /// constant decides it. **Nothing where one's size is not known**, by its type or by `workedOut`, so none is
        /// counted as no bytes.
        std::optional<std::uint64_t> sharedBytesOf(
            const std::span<const std::uint32_t> words, const Specialization& set)
        {
            std::vector<std::optional<std::uint64_t>> bytes(words[3]);
            std::vector<std::optional<std::uint32_t>> values(words[3]);
            std::vector<std::uint32_t> pointees(words[3], 0);
            std::map<std::uint32_t, std::uint32_t> specIds;
            std::optional<std::uint64_t> shared = 0;

            const auto specialized = [&](const std::uint32_t id, const std::uint32_t otherwise) {
                const auto specId = specIds.find(id);
                const auto given = specId == specIds.end() ? set.end() : set.find(specId->second);
                return given == set.end() ? otherwise : given->second;
            };
            const auto times = [](const std::optional<std::uint64_t> each, const std::optional<std::uint32_t> count) {
                return each.has_value() && count.has_value() ? std::optional(*each * *count) : std::nullopt;
            };

            forEachDeclaration(words, [&](const Instruction& read) {
                const auto operand = [&](const std::size_t index) { return read.operand(index); };
                switch (read.getOp())
                {
                    case spv::OpDecorate:
                        if (operand(1) == spv::DecorationSpecId)
                            specIds[operand(0)] = operand(2);
                        break;
                    case spv::OpTypeBool:
                        bytes[operand(0)] = 4;
                        break;
                    case spv::OpTypeInt:
                    case spv::OpTypeFloat:
                        if (operand(1) == 32)
                            bytes[operand(0)] = 4;
                        break;
                    case spv::OpTypeVector:
                    case spv::OpTypeMatrix:
                        bytes[operand(0)] = times(bytes[operand(1)], operand(2));
                        break;
                    case spv::OpConstant:
                        values[operand(1)] = operand(2);
                        break;
                    case spv::OpConstantTrue:
                        values[operand(1)] = 1;
                        break;
                    case spv::OpConstantFalse:
                        values[operand(1)] = 0;
                        break;
                    case spv::OpSpecConstant:
                        values[operand(1)] = specialized(operand(1), operand(2));
                        break;
                    case spv::OpSpecConstantTrue:
                        values[operand(1)] = specialized(operand(1), 1);
                        break;
                    case spv::OpSpecConstantFalse:
                        values[operand(1)] = specialized(operand(1), 0);
                        break;
                    case spv::OpSpecConstantOp:
                        values[operand(1)] = workedOut(read, values);
                        break;
                    case spv::OpTypeArray:
                        bytes[operand(0)] = times(bytes[operand(1)], values[operand(2)]);
                        break;
                    case spv::OpTypePointer:
                        pointees[operand(0)] = operand(2);
                        break;
                    case spv::OpVariable:
                        if (operand(2) == spv::StorageClassWorkgroup)
                        {
                            const std::optional<std::uint64_t> held = bytes[pointees[operand(0)]];
                            shared = shared.has_value() && held.has_value() ? std::optional(*shared + *held)
                                                                            : std::nullopt;
                        }
                        break;
                    default:
                        break;
                }
            });
            return shared;
        }

        /// The most `sharedBytesOf` any specialization of the shipped module `name` takes: a boolean constant takes
        /// both its values, and a number those its pass gives it, which are the shadow filter's levels and sets of
        /// fields. A number of another module has no values here, and is a failure, as shared memory of no known size
        /// is.
        std::uint64_t sharedBytesMost(const std::string& name, const std::vector<std::uint32_t>& words)
        {
            std::vector<Specialization> every{ {} };
            for (const ModuleSpecConstant& constant : readInterface(words).mSpecConstants)
            {
                std::vector<std::uint32_t> taken;
                if (constant.mKind == SpecKind::Bool)
                    taken = { 0, 1 };
                else if (name == "shadowfilter.comp.spv" && constant.mId == Shaders::SHADOW_SPEC_LEVEL)
                    for (std::uint32_t level = 0; level < Shaders::SHADOW_FILTER_LEVELS; ++level)
                        taken.push_back(level);
                else if (name == "shadowfilter.comp.spv" && constant.mId == Shaders::SHADOW_SPEC_FIELDS)
                    for (std::uint32_t fields = 1; fields < 1u << Shaders::SHADOW_FIELD_COUNT; ++fields)
                        taken.push_back(fields);
                else
                    ADD_FAILURE() << name << ": no values for its specialization constant " << constant.mId;

                std::vector<Specialization> wider;
                for (const Specialization& set : every)
                    for (const std::uint32_t value : taken)
                    {
                        wider.push_back(set);
                        wider.back()[constant.mId] = value;
                    }
                every = std::move(wider);
            }

            std::uint64_t most = 0;
            for (const Specialization& set : every)
            {
                const std::optional<std::uint64_t> bytes = sharedBytesOf(words, set);
                EXPECT_TRUE(bytes.has_value()) << name << " holds shared memory of no known size";
                most = std::max(most, bytes.value_or(0));
            }
            return most;
        }

        /// **An array a specialization constant sizes is counted at each of its sizes**, by hand off each module's
        /// GLSL: a square's side is the workgroup's eight pixels and its reach on both sides.
        TEST(RtxSpirvInterfaceTest, sharedMemoryIsCountedAtEverySpecialization)
        {
            const auto readShipped = [](const std::string& name) {
                return readSpirv(std::filesystem::path(OPENMW_RTX_SHADER_DIR) / name);
            };

            // The classification's square is 8 + 2·8 = 24: three rows of words, 3·24·4 = 288, the widest penumbra's
            // word, 4, and the columns' pairs, 8·24·8 = 1536. The shares and their squares beside them are one row
            // each where the field is bits, 2·24·4 = 192, and 24·24·4 + 8·24·4 = 3072 where it is a fraction.
            const std::vector<std::uint32_t> tiles = readShipped("shadowtiles.comp.spv");
            EXPECT_EQ(sharedBytesOf(tiles, { { Shaders::SHADOW_TILES_SPEC_FRACTION, 0 } }), 2020u);
            EXPECT_EQ(sharedBytesOf(tiles, { { Shaders::SHADOW_TILES_SPEC_FRACTION, 1 } }), 4900u);

            // Each field's pair, the normal's word and the position: 8·fields + 4 + 12 bytes a pixel of a square
            // that reaches one level's step, 8 + 2·1 = 10 at the first and 8 + 2·4 = 16 at the last.
            const std::vector<std::uint32_t> filter = readShipped("shadowfilter.comp.spv");
            const auto filterAt = [&](const std::uint32_t level, const std::uint32_t fields) {
                return sharedBytesOf(
                    filter, { { Shaders::SHADOW_SPEC_LEVEL, level }, { Shaders::SHADOW_SPEC_FIELDS, fields } });
            };
            EXPECT_EQ(filterAt(0, 1), 2400u) << "10·10·24";
            EXPECT_EQ(filterAt(0, 3), 3200u) << "10·10·32";
            EXPECT_EQ(filterAt(2, 2), 6144u) << "16·16·24";
            EXPECT_EQ(filterAt(2, 3), 8192u) << "16·16·32";

            struct Most
            {
                const char* mModule;
                std::uint64_t mBytes;
            };
            for (const Most& held : {
                     Most{ "shadowtiles.comp.spv", 4900 },
                     Most{ "shadowfilter.comp.spv", 8192 },
                     // The clamp's square is 8 + 2·2 = 12, of five colours or points and a pair, 68 bytes a pixel:
                     // 9792. The ring's is 8 + 2·4 = 16, a float each: 1024.
                     Most{ "accumulateclamp.comp.spv", 10816 },
                     // The wide level's tile is 8 + 2·2 = 12, of 16 + 3·12 = 52 bytes a pixel.
                     Most{ "atrous.comp.spv", 7488 },
                     Most{ "atrouscompose.comp.spv", 7488 },
                 })
                EXPECT_EQ(sharedBytesMost(held.mModule, readShipped(held.mModule)), held.mBytes) << held.mModule;
        }

        /// **A length nothing here can work out leaves no count, and never one short of it**: an array of words as
        /// long as a constant of three and itself come to by `op`, six by a sum and nine by a product, four bytes
        /// each; and by a division, which `workedOut` does not know, no answer.
        TEST(RtxSpirvInterfaceTest, sharedMemoryOfALengthNotKnownHasNoCount)
        {
            enum : std::uint32_t
            {
                Uint = 1,
                Three,
                Length,
                Array,
                Pointer,
                Variable,
            };
            const auto bytesBy = [](const spv::Op op) {
                std::vector<std::uint32_t> words{ spv::MagicNumber, 0x00010600u, 0u, Variable + 1, 0u };
                for (const std::vector<std::uint32_t>& each : { instruction(spv::OpTypeInt, { Uint, 32, 0 }),
                         instruction(spv::OpSpecConstant, { Uint, Three, 3 }),
                         instruction(
                             spv::OpSpecConstantOp, { Uint, Length, static_cast<std::uint32_t>(op), Three, Three }),
                         instruction(spv::OpTypeArray, { Array, Uint, Length }),
                         instruction(spv::OpTypePointer, { Pointer, spv::StorageClassWorkgroup, Array }),
                         instruction(spv::OpVariable, { Pointer, Variable, spv::StorageClassWorkgroup }) })
                    words.insert(words.end(), each.begin(), each.end());
                return sharedBytesOf(words, {});
            };
            EXPECT_EQ(bytesBy(spv::OpIAdd), std::optional<std::uint64_t>(24));
            EXPECT_EQ(bytesBy(spv::OpIMul), std::optional<std::uint64_t>(36));
            EXPECT_EQ(bytesBy(spv::OpUDiv), std::nullopt);
        }

        /// **The widest workgroup and the most shared memory any module declares are the floors a device is held to**
        /// (`sWorkgroupLanesFloor`, `sSharedMemoryFloor`): each module's `LocalSize` multiplied out, and the bytes of
        /// its variables in workgroup storage at the specialization that takes the most (`sharedBytesMost`). Read in
        /// every module the build ships, so a kernel declared wider than a device was asked for fails here, and the
        /// floors are no higher than the widest of them.
        TEST(RtxSpirvInterfaceTest, theWidestWorkgroupAndTheMostSharedMemoryAreTheDevicesFloors)
        {
            std::uint32_t lanesMost = 0;
            std::uint64_t sharedMost = 0;
            forEachShippedModule([&](const std::string& name, const std::vector<std::uint32_t>& words) {
                forEachDeclaration(words, [&](const Instruction& read) {
                    if (read.getOp() == spv::OpExecutionMode && read.operand(1) == spv::ExecutionModeLocalSize)
                        lanesMost = std::max(lanesMost, read.operand(2) * read.operand(3) * read.operand(4));
                });
                sharedMost = std::max(sharedMost, sharedBytesMost(name, words));
            });

            EXPECT_EQ(lanesMost, sWorkgroupLanesFloor);
            EXPECT_EQ(sharedMost, sSharedMemoryFloor);
        }

        /// **A row of the storage table a device may lack is one a module stores in**: the table's optional rows are
        /// what a device is asked for before it is chosen (`getRequiredFormats`), so one no module stores in refuses
        /// a device for nothing. Read in every module the build ships: each `OpTypeImage` that is storage
        /// (`Sampled` two) and no texel buffer, by the format it declares, which is a row. An image declared with
        /// none is stored in whatever the host made it, and the one optional row stored in that way alone is named
        /// here: the summed picture's sixteen bits, which the tone writes through the binding its eight-bit picture
        /// takes. The other way round needs no test: an image is made from a row, and every row is mandatory or
        /// asked.
        TEST(RtxSpirvInterfaceTest, aRowADeviceMayLackIsStoredInByAModule)
        {
            constexpr std::array sStoredUndeclared{ TONE_DEEP_FORMAT };

            struct Spelled
            {
                spv::ImageFormat mSpirv;
                Shaders::StorageFormat mStorage;
            };
            constexpr std::array sSpelled{
                Spelled{ spv::ImageFormatRgba8, Shaders::StorageFormat::Rgba8 },
                Spelled{ spv::ImageFormatR8, Shaders::StorageFormat::R8 },
                Spelled{ spv::ImageFormatRg8, Shaders::StorageFormat::Rg8 },
                Spelled{ spv::ImageFormatR16, Shaders::StorageFormat::R16 },
                Spelled{ spv::ImageFormatR16f, Shaders::StorageFormat::R16f },
                Spelled{ spv::ImageFormatR32f, Shaders::StorageFormat::R32f },
                Spelled{ spv::ImageFormatR32ui, Shaders::StorageFormat::R32ui },
                Spelled{ spv::ImageFormatRg16f, Shaders::StorageFormat::Rg16f },
                Spelled{ spv::ImageFormatRg32f, Shaders::StorageFormat::Rg32f },
                Spelled{ spv::ImageFormatRg32ui, Shaders::StorageFormat::Rg32ui },
                Spelled{ spv::ImageFormatRgba16, Shaders::StorageFormat::Rgba16 },
                Spelled{ spv::ImageFormatRgba16f, Shaders::StorageFormat::Rgba16f },
                Spelled{ spv::ImageFormatRgba32f, Shaders::StorageFormat::Rgba32f },
                Spelled{ spv::ImageFormatRgba32ui, Shaders::StorageFormat::Rgba32ui },
                Spelled{ spv::ImageFormatR8ui, Shaders::StorageFormat::R8ui },
            };
            ASSERT_EQ(sSpelled.size(), sStorageFormats.size());

            std::array<bool, sStorageFormats.size()> stored{};
            forEachShippedModule([&](const std::string& name, const std::vector<std::uint32_t>& words) {
                forEachDeclaration(words, [&](const Instruction& read) {
                    // After the result and the sampled type: `Dim`, depth, arrayed, multisampled, `Sampled`
                    // and the format.
                    if (read.getOp() != spv::OpTypeImage || read.operand(6) != 2 || read.operand(2) == spv::DimBuffer
                        || read.operand(7) == spv::ImageFormatUnknown)
                        return;
                    const auto spelled
                        = std::ranges::find(sSpelled, static_cast<spv::ImageFormat>(read.operand(7)), &Spelled::mSpirv);
                    if (spelled == sSpelled.end())
                        ADD_FAILURE() << name << " stores an image in SPIR-V format " << read.operand(7)
                                      << ", which is no row";
                    else
                        stored[static_cast<std::size_t>(spelled->mStorage)] = true;
                });
            });

            for (const Shaders::StorageFormat undeclared : sStoredUndeclared)
            {
                EXPECT_FALSE(stored[static_cast<std::size_t>(undeclared)])
                    << rowOf(undeclared).mQualifier << " is declared by a module, and named here for nothing";
                stored[static_cast<std::size_t>(undeclared)] = true;
            }
            for (const StorageFormatRow& row : sStorageFormats)
                if (row.mSupport == StorageSupport::Optional)
                    EXPECT_TRUE(stored[static_cast<std::size_t>(row.mStorage)])
                        << row.mQualifier << " is asked of every device and stored in by no module";
        }

        /// **No access a module makes by address claims more alignment than a buffer's memory starts on**
        /// (`sReferenceAlignment`): a load or a store through a `buffer_reference` carries the alignment its
        /// declaration claims, and memory that started short of it was a pose buffer AMD's Windows driver put on eight
        /// bytes under a claim of sixteen. Read in every module the build ships, so a claim of a constant the
        /// buffer's maximum does not name fails here. The greatest claim is the maximum itself, which no module
        /// would make were the maximum larger than it has to be.
        TEST(RtxSpirvInterfaceTest, noAccessByAddressClaimsMoreThanABufferStartsOn)
        {
            std::uint32_t most = 0;
            std::size_t accesses = 0;
            forEachShippedModule([&](const std::string& name, const std::vector<std::uint32_t>& words) {
                forEachInstruction(words, [&](const Instruction& read) {
                    // Where the memory operands start: after a load's type, result and pointer, and after a store's
                    // or a copy's two pointers. An `Aligned` mask's literal is the first that follows, as it is the
                    // lowest bit of the mask that takes one.
                    const spv::Op op = read.getOp();
                    const std::size_t mask = op == spv::OpLoad            ? 3
                        : (op == spv::OpStore || op == spv::OpCopyMemory) ? 2
                                                                          : 0;
                    if (mask == 0 || read.getOperandCount() <= mask + 1
                        || (read.operand(mask) & spv::MemoryAccessAlignedMask) == 0)
                        return;
                    ++accesses;
                    most = std::max(most, read.operand(mask + 1));
                    EXPECT_LE(read.operand(mask + 1), sReferenceAlignment) << name;
                });
            });

            ASSERT_GT(accesses, 0u) << "no access by address in " << OPENMW_RTX_SHADER_DIR;
            EXPECT_EQ(most, sReferenceAlignment);
        }

        /// **No module but the trace's stages binds a stage image**, which is what lets the frame's arena lay the
        /// denoiser's and the upscaler's images over them: `GBuffer::declareStages` spans them over the trace alone
        /// (`FrameStep::Trace`), and a pass after it that read one would read another image's bits. Read in every
        /// module the build ships, so a new reader fails here and not as a picture that moves.
        TEST(RtxSpirvInterfaceTest, onlyTheTracesStagesBindItsStageImages)
        {
            std::vector<std::string> binding;
            forEachShippedModule([&](const std::string& name, const std::vector<std::uint32_t>& words) {
                const ModuleInterface read = readInterface(words);
                if (std::ranges::any_of(read.mBindings, [](const ModuleBinding& bound) {
                        return bound.mSet == Shaders::SET_CHANNELS && Shaders::isStageImage(bound.mBinding);
                    }))
                    binding.push_back(name);
            });
            std::ranges::sort(binding);

            EXPECT_EQ(binding,
                (std::vector<std::string>{ "bounce.comp.spv", "direct.comp.spv", "lamplists.comp.spv",
                    "landing.comp.spv", "media.comp.spv", "paint.comp.spv", "panes.comp.spv", "unbounced.comp.spv",
                    "visibility.comp.spv" }));
        }

        /// **The trace's own kinds read as theirs**: the scene's top-level structure, the bindless
        /// textures as images in an array of no stated length, which is a count of nought, and the
        /// samplers a read pairs them with, `TEXTURE_SAMPLERS` of them.
        TEST(RtxSpirvInterfaceTest, aStructureAndAnArrayOfNoLengthAreReadAsWhatTheyAre)
        {
            const std::vector<ModuleBinding> bindings = bindingsOf("visibility.comp.spv");
            EXPECT_TRUE(std::ranges::any_of(bindings, [](const ModuleBinding& bound) {
                return bound.mKind == DescriptorKind::AccelerationStructure && bound.mCount == 1;
            })) << "no top-level structure";
            EXPECT_TRUE(std::ranges::any_of(bindings, [](const ModuleBinding& bound) {
                return bound.mKind == DescriptorKind::SampledImage && bound.mCount == 0;
            })) << "no array of textures of no length";
            EXPECT_TRUE(std::ranges::any_of(bindings, [](const ModuleBinding& bound) {
                return bound.mKind == DescriptorKind::BareSampler && bound.mCount == Shaders::TEXTURE_SAMPLERS;
            })) << "no array of the textures' samplers";

            const std::vector<std::uint32_t> notAModule{ 1u, 2u, 3u, 4u, 5u };
            EXPECT_THROW(readInterface(notAModule), InputError);

            // **A module cut short is refused as the installation's**, as its file is: the pane
            // filter's words to the first word of its first instruction longer than one, whose length
            // then runs past the end.
            std::vector<std::uint32_t> cut = readSpirv(std::filesystem::path(OPENMW_RTX_SHADER_DIR) / "pane.comp.spv");
            std::size_t at = 5;
            while ((cut[at] >> 16) < 2)
                at += cut[at] >> 16;
            cut.resize(at + 1);
            EXPECT_THROW(readInterface(cut), InputError);

            // **An instruction shorter than its opcode is refused, and not read past**: a module that
            // ends in a decoration of a set with no set in it, a type with no id, and a variable with
            // no id after its type, each a whole instruction the module holds.
            const std::vector<std::uint32_t> header{ spv::MagicNumber, 0x00010600u, 0u, 1u, 0u };
            const std::uint32_t set = spv::DecorationDescriptorSet;
            for (const std::vector<std::uint32_t>& last :
                { std::vector<std::uint32_t>{ (3u << 16) | spv::OpDecorate, 1u, set },
                    std::vector<std::uint32_t>{ (1u << 16) | spv::OpTypeStruct },
                    std::vector<std::uint32_t>{ (2u << 16) | spv::OpVariable, 7u } })
            {
                std::vector<std::uint32_t> shortened = header;
                shortened.insert(shortened.end(), last.begin(), last.end());
                EXPECT_THROW(readInterface(shortened), InputError) << "opcode " << (last[0] & 0xffffu);
            }
            std::vector<std::uint32_t> whole = header;
            whole.insert(whole.end(), { (4u << 16) | spv::OpDecorate, 1u, set, 0u });
            EXPECT_NO_THROW(readInterface(whole)) << "a decoration of a set, whole";

            // **Only the declarations are read**: an instruction in a function's body that would be refused, a
            // variable with no id, is past the first `OpFunction`, where no declaration stands.
            std::vector<std::uint32_t> bodied = whole;
            bodied.insert(
                bodied.end(), { (5u << 16) | spv::OpFunction, 0u, 1u, 0u, 0u, (2u << 16) | spv::OpVariable, 7u });
            EXPECT_NO_THROW(readInterface(bodied)) << "a function's body read";

            // A member's index is under the module's length, as every member is a word of its structure: one past
            // it is refused before anything is made for it.
            std::vector<std::uint32_t> farMember = header;
            farMember.insert(farMember.end(),
                { (5u << 16) | spv::OpMemberDecorate, 1u, static_cast<std::uint32_t>(header.size() + 5),
                    spv::DecorationOffset, 0u });
            EXPECT_THROW(readInterface(farMember), InputError) << "a member past the module";
        }

        /// **The rest of a module's interface reads as its GLSL states it**: the line pass's vertex stage reads a
        /// position of three components and a colour of four, and its push block ends where `LineConstants` does,
        /// eighty-four bytes in; the interface's fragment stage specializes on one `bool` and its vertex stage on
        /// nothing, and a module the build counts in specializes on its census's word as well.
        TEST(RtxSpirvInterfaceTest, inputsThePushBlocksEndAndTheSpecializationConstantsReadAsTheGlslStatesThem)
        {
            const ModuleInterface line = interfaceOf("line.vert.spv");
            EXPECT_EQ(line.mInputs,
                (std::vector<ModuleInput>{
                    { .mLocation = 0, .mComponents = 3 }, { .mLocation = 1, .mComponents = 4 } }));
            EXPECT_EQ(line.mPushEnd, std::optional<std::uint32_t>(84u));

            const ModuleInterface gui = interfaceOf("gui.vert.spv");
            EXPECT_EQ(gui.mInputs,
                (std::vector<ModuleInput>{ { .mLocation = 0, .mComponents = 3 }, { .mLocation = 1, .mComponents = 4 },
                    { .mLocation = 2, .mComponents = 2 } }));
            EXPECT_EQ(gui.mPushEnd, std::nullopt) << "a stage pushed nothing has a push block";
            EXPECT_TRUE(gui.mSpecConstants.empty());

            EXPECT_EQ(interfaceOf("gui.frag.spv").mSpecConstants,
                (std::vector<ModuleSpecConstant>{
                    { .mId = Shaders::GUI_SPEC_PREMULTIPLIED, .mKind = SpecKind::Bool } }));
            const std::vector<ModuleSpecConstant> counted
                = interfaceOf("gui.frag.spv", OPENMW_RTX_CENSUS_SHADER_DIR).mSpecConstants;
            EXPECT_EQ(counted.size(), 2u);
            EXPECT_TRUE(std::ranges::find(
                            counted, ModuleSpecConstant{ .mId = Shaders::SPEC_CENSUS_KERNEL, .mKind = SpecKind::Word })
                != counted.end())
                << "the census's word is no specialization of a counted module";
        }

        /// **A push block's end is where its last byte is read**, through a nested structure, an array and a matrix: a
        /// block of a `float` at nought and, at sixteen, a structure of a three-element array of `vec2` strided by
        /// eight and a matrix strided by sixteen at twenty-four. The array ends at 2·8 + 8 = 24 into the structure. A
        /// column-major `mat2x3`, two columns of three, ends at 24 + 16 + 3·4 = 52, so the block at 16 + 52 = 68;
        /// row-major, its three rows of two end at 24 + 2·16 + 2·4 = 64, and the block at 80. A `mat3x2` is the same
        /// two the other way round.
        TEST(RtxSpirvInterfaceTest, aPushBlocksEndIsItsLastByteThroughStructuresArraysAndMatrices)
        {
            enum : std::uint32_t
            {
                Float = 1,
                Uint,
                Vec2,
                Vec3,
                Mat2x3,
                Three,
                Array,
                Inner,
                Block,
                Pointer,
                Variable,
            };
            const auto module = [&](const bool rowMajor, const std::uint32_t columns) {
                std::vector<std::uint32_t> words{ spv::MagicNumber, 0x00010600u, 0u, Variable + 1, 0u };
                for (const std::vector<std::uint32_t>& each :
                    { instruction(spv::OpDecorate, { Array, spv::DecorationArrayStride, 8 }),
                        instruction(spv::OpMemberDecorate, { Inner, 0, spv::DecorationOffset, 0 }),
                        instruction(spv::OpMemberDecorate, { Inner, 1, spv::DecorationOffset, 24 }),
                        instruction(spv::OpMemberDecorate, { Inner, 1, spv::DecorationMatrixStride, 16 }),
                        rowMajor ? instruction(spv::OpMemberDecorate, { Inner, 1, spv::DecorationRowMajor })
                                 : instruction(spv::OpMemberDecorate, { Inner, 1, spv::DecorationColMajor }),
                        instruction(spv::OpMemberDecorate, { Block, 0, spv::DecorationOffset, 0 }),
                        instruction(spv::OpMemberDecorate, { Block, 1, spv::DecorationOffset, 16 }),
                        instruction(spv::OpTypeFloat, { Float, 32 }), instruction(spv::OpTypeInt, { Uint, 32, 0 }),
                        instruction(spv::OpTypeVector, { Vec2, Float, 2 }),
                        instruction(spv::OpTypeVector, { Vec3, Float, 3 }),
                        instruction(spv::OpTypeMatrix, { Mat2x3, columns == 2 ? Vec3 : Vec2, columns }),
                        instruction(spv::OpConstant, { Uint, Three, 3 }),
                        instruction(spv::OpTypeArray, { Array, Vec2, Three }),
                        instruction(spv::OpTypeStruct, { Inner, Array, Mat2x3 }),
                        instruction(spv::OpTypeStruct, { Block, Float, Inner }),
                        instruction(spv::OpTypePointer, { Pointer, spv::StorageClassPushConstant, Block }),
                        instruction(spv::OpVariable, { Pointer, Variable, spv::StorageClassPushConstant }) })
                    words.insert(words.end(), each.begin(), each.end());
                return words;
            };

            EXPECT_EQ(readInterface(module(false, 2)).mPushEnd, std::optional<std::uint32_t>(68u));
            EXPECT_EQ(readInterface(module(true, 2)).mPushEnd, std::optional<std::uint32_t>(80u))
                << "a row-major matrix strided by its rows";
            EXPECT_EQ(readInterface(module(false, 3)).mPushEnd, std::optional<std::uint32_t>(80u));
            EXPECT_EQ(readInterface(module(true, 3)).mPushEnd, std::optional<std::uint32_t>(68u));
        }

        /// **A block's types are walked to `sTypeDepthMost` levels, and a module past it is refused**: a push block
        /// of a structure in a structure, `depth` deep, round a `float` at nought ends at 4 at 64 levels; one more
        /// level, or a structure that holds itself, which SPIR-V forbids and a malformed module names, is refused
        /// rather than walked until the stack ends.
        TEST(RtxSpirvInterfaceTest, aBlockNestedPastItsDeepestOrRoundACycleIsRefused)
        {
            // Ids: the float, then a structure a level, the outermost the block, then its pointer and variable. The
            // innermost holds the float, and where `cycle` says, the block's own first member is the block.
            const auto module = [&](const std::uint32_t depth, const bool cycle) {
                constexpr std::uint32_t sFloat = 1;
                const std::uint32_t block = sFloat + depth;
                const std::uint32_t pointer = block + 1;
                const std::uint32_t variable = pointer + 1;
                std::vector<std::uint32_t> words{ spv::MagicNumber, 0x00010600u, 0u, variable + 1, 0u };
                const auto add = [&](const std::vector<std::uint32_t>& each) {
                    words.insert(words.end(), each.begin(), each.end());
                };
                for (std::uint32_t structure = sFloat + 1; structure <= block; ++structure)
                    add(instruction(spv::OpMemberDecorate, { structure, 0, spv::DecorationOffset, 0 }));
                add(instruction(spv::OpTypeFloat, { sFloat, 32 }));
                for (std::uint32_t structure = sFloat + 1; structure <= block; ++structure)
                    add(instruction(spv::OpTypeStruct, { structure, cycle ? structure : structure - 1 }));
                add(instruction(spv::OpTypePointer, { pointer, spv::StorageClassPushConstant, block }));
                add(instruction(spv::OpVariable, { pointer, variable, spv::StorageClassPushConstant }));
                return words;
            };

            // The block and 63 structures in it: the float, the 64th level, is the deepest read.
            EXPECT_EQ(readInterface(module(sTypeDepthMost, false)).mPushEnd, std::optional<std::uint32_t>(4u));
            EXPECT_THROW(readInterface(module(sTypeDepthMost + 1, false)), InputError) << "a level past the deepest";
            EXPECT_THROW(readInterface(module(1, true)), InputError) << "a structure that holds itself";
        }

        /// **A layout C++ cannot mirror is refused**: a structure of a 64-bit address at nought and a `uint` at eight
        /// ends at twelve, and C++ rounds it to its eight-byte alignment, sixteen. A member after it at twelve stands
        /// where C++ has padding, and one at sixteen where C++ has the next member; an array of it strided by twelve
        /// is short of C++'s stride, and one strided by sixteen is C++'s.
        TEST(RtxSpirvInterfaceTest, aLayoutCppCannotMirrorIsRefused)
        {
            enum : std::uint32_t
            {
                Float = 1,
                Uint,
                Uint64,
                Two,
                Inner,
                Array,
                Block,
                Pointer,
                Variable,
            };
            const auto module = [&](const std::uint32_t after, const std::uint32_t stride) {
                std::vector<std::uint32_t> words{ spv::MagicNumber, 0x00010600u, 0u, Variable + 1, 0u };
                for (const std::vector<std::uint32_t>& each :
                    { instruction(spv::OpDecorate, { Array, spv::DecorationArrayStride, stride }),
                        instruction(spv::OpMemberDecorate, { Inner, 0, spv::DecorationOffset, 0 }),
                        instruction(spv::OpMemberDecorate, { Inner, 1, spv::DecorationOffset, 8 }),
                        instruction(spv::OpMemberDecorate, { Block, 0, spv::DecorationOffset, 0 }),
                        instruction(spv::OpMemberDecorate, { Block, 1, spv::DecorationOffset, after }),
                        instruction(spv::OpMemberDecorate, { Block, 2, spv::DecorationOffset, 64 }),
                        instruction(spv::OpTypeFloat, { Float, 32 }), instruction(spv::OpTypeInt, { Uint, 32, 0 }),
                        instruction(spv::OpTypeInt, { Uint64, 64, 0 }), instruction(spv::OpConstant, { Uint, Two, 2 }),
                        instruction(spv::OpTypeStruct, { Inner, Uint64, Uint }),
                        instruction(spv::OpTypeArray, { Array, Inner, Two }),
                        instruction(spv::OpTypeStruct, { Block, Inner, Float, Array }),
                        instruction(spv::OpTypePointer, { Pointer, spv::StorageClassPushConstant, Block }),
                        instruction(spv::OpVariable, { Pointer, Variable, spv::StorageClassPushConstant }) })
                    words.insert(words.end(), each.begin(), each.end());
                return words;
            };

            EXPECT_EQ(readInterface(module(16, 16)).mPushEnd, std::optional<std::uint32_t>(64u + 16u + 12u))
                << "the layout C++ has";
            EXPECT_THROW(readInterface(module(12, 16)), InputError) << "a member in the padding C++ gives a structure";
            EXPECT_THROW(readInterface(module(16, 12)), InputError) << "an array strided short of C++'s";
        }

        /// **A module no compiler wrote is refused where it is read, and never read past**: an instruction shorter
        /// than its opcode's, here a decoration with no decoration, and a decoration of a member its structure
        /// does not declare. A block of a `float` and a `uint` has members 0 and 1: decorated at 0 and 1 it ends
        /// at 4 + 4, at member 2 it is refused, where the decoration was kept and read by nobody, and so is a
        /// member of an id that is no structure.
        TEST(RtxSpirvInterfaceTest, anInstructionCutShortAndAMemberTheStructureLacksAreRefused)
        {
            enum : std::uint32_t
            {
                Float = 1,
                Uint,
                Block,
                Pointer,
                Variable,
            };
            const auto module = [&](const std::vector<std::vector<std::uint32_t>>& decorations) {
                std::vector<std::uint32_t> words{ spv::MagicNumber, 0x00010600u, 0u, Variable + 1, 0u };
                const auto add = [&](const std::vector<std::uint32_t>& each) {
                    words.insert(words.end(), each.begin(), each.end());
                };
                add(instruction(spv::OpMemberDecorate, { Block, 0, spv::DecorationOffset, 0 }));
                add(instruction(spv::OpMemberDecorate, { Block, 1, spv::DecorationOffset, 4 }));
                for (const std::vector<std::uint32_t>& each : decorations)
                    add(each);
                add(instruction(spv::OpTypeFloat, { Float, 32 }));
                add(instruction(spv::OpTypeInt, { Uint, 32, 0 }));
                add(instruction(spv::OpTypeStruct, { Block, Float, Uint }));
                add(instruction(spv::OpTypePointer, { Pointer, spv::StorageClassPushConstant, Block }));
                add(instruction(spv::OpVariable, { Pointer, Variable, spv::StorageClassPushConstant }));
                return words;
            };
            const auto refusal = [&](const std::vector<std::uint32_t>& decoration) -> std::string {
                try
                {
                    readInterface(module({ decoration }));
                }
                catch (const InputError& refused)
                {
                    return refused.what();
                }
                return "read";
            };

            EXPECT_EQ(readInterface(module({})).mPushEnd, std::optional<std::uint32_t>(8u));
            // The two members' decorations are words 5 to 14, so the one added stands at word 15.
            EXPECT_EQ(refusal(instruction(spv::OpDecorate, { Block })),
                "the instruction at word 15, of opcode 71, has 1 operands and none at 1");
            EXPECT_EQ(refusal(instruction(spv::OpMemberDecorate, { Block, 1, spv::DecorationOffset })),
                "the instruction at word 15, of opcode 72, has 3 operands and none at 3");
            EXPECT_EQ(refusal(instruction(spv::OpMemberDecorate, { Block, 2, spv::DecorationRowMajor })),
                "member 2 of %3 is decorated, and the structure has 2 members");
            EXPECT_EQ(refusal(instruction(spv::OpMemberDecorate, { Float, 0, spv::DecorationRowMajor })),
                "%1 has a member decorated and is no structure");
        }
    }
}
