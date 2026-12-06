#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <limits>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

// The headers' `HasResultAndType` is behind this switch.
#define SPV_ENABLE_UTILITY_CODE
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>

#include <components/rtx/common/error.hpp>
#include <components/rtxvulkan/spirv/spirvpin.hpp>

namespace Rtx
{
    namespace
    {
        void append(std::vector<std::uint32_t>& words, spv::Op op, std::initializer_list<std::uint32_t> operands)
        {
            words.push_back(static_cast<std::uint32_t>(operands.size() + 1) << spv::WordCountShift
                | static_cast<std::uint32_t>(op));
            words.insert(words.end(), operands.begin(), operands.end());
        }

        std::vector<std::uint32_t> spell(std::string_view text)
        {
            std::vector<std::uint32_t> words(text.size() / 4 + 1, 0);
            for (std::size_t at = 0; at < text.size(); ++at)
                words[at / 4] |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(text[at])) << (8 * (at % 4));
            return words;
        }

        /// One compute entry point of straight-line arithmetic on named inputs, laid out in the
        /// sections SPIR-V orders a module by — all the pinning is ever handed that matters here.
        class Writer
        {
            // First, because every id below is counted off it as it is initialised.
            std::uint32_t mNext = 1;
            std::uint32_t mLabel = mNext++;
            std::map<std::uint32_t, std::string> mNames;

        public:
            /// @param glsl whether the module imports `GLSL.std.450`, as every module `glslc` writes does.
            explicit Writer(bool glsl = true)
            {
                append(mCapabilities, spv::OpCapability, { spv::CapabilityShader });
                append(mCapabilities, spv::OpCapability, { spv::CapabilityFloat16 });
                if (glsl)
                    importSet(mGlsl, "GLSL.std.450");

                append(mTypes, spv::OpTypeVoid, { mVoid });
                append(mTypes, spv::OpTypeFunction, { mFunctionType, mVoid });
                append(mTypes, spv::OpTypeFloat, { mFloat, 32 });
                append(mTypes, spv::OpTypeFloat, { mHalf, 16 });
                append(mTypes, spv::OpTypeVector, { mVec2, mFloat, 2 });
                append(mTypes, spv::OpTypeVector, { mVec3, mFloat, 3 });
                append(mTypes, spv::OpTypeMatrix, { mMat2, mVec2, 2 });
                append(mTypes, spv::OpTypeMatrix, { mMat3, mVec3, 3 });
            }

            std::uint32_t mVoid = fresh();
            std::uint32_t mFunctionType = fresh();
            std::uint32_t mFloat = fresh();
            std::uint32_t mHalf = fresh();
            std::uint32_t mVec2 = fresh();
            std::uint32_t mVec3 = fresh();
            std::uint32_t mMat2 = fresh();
            std::uint32_t mMat3 = fresh();
            std::uint32_t mGlsl = fresh();
            std::uint32_t mMain = fresh();

            std::uint32_t fresh() { return mNext++; }

            /// A value of `type` nothing computes, which the description calls `name`.
            std::uint32_t input(std::uint32_t type, const std::string& name)
            {
                const std::uint32_t id = fresh();
                append(mTypes, spv::OpUndef, { type, id });
                mNames[id] = name;
                return id;
            }

            std::uint32_t op(spv::Op op, std::uint32_t type, std::initializer_list<std::uint32_t> operands)
            {
                const std::uint32_t id = fresh();
                std::vector<std::uint32_t> all{ type, id };
                all.insert(all.end(), operands.begin(), operands.end());
                mBody.push_back(
                    static_cast<std::uint32_t>(all.size() + 1) << spv::WordCountShift | static_cast<std::uint32_t>(op));
                mBody.insert(mBody.end(), all.begin(), all.end());
                return id;
            }

            std::uint32_t glsl(std::uint32_t type, GLSLstd450 which, std::initializer_list<std::uint32_t> operands)
            {
                const std::uint32_t id = fresh();
                std::vector<std::uint32_t> all{ type, id, mGlsl, static_cast<std::uint32_t>(which) };
                all.insert(all.end(), operands.begin(), operands.end());
                mBody.push_back(static_cast<std::uint32_t>(all.size() + 1) << spv::WordCountShift
                    | static_cast<std::uint32_t>(spv::OpExtInst));
                mBody.insert(mBody.end(), all.begin(), all.end());
                return id;
            }

            void raw(std::vector<std::uint32_t>& section, spv::Op op, std::initializer_list<std::uint32_t> operands)
            {
                append(section, op, operands);
            }

            void decorate(std::uint32_t id, spv::Decoration decoration)
            {
                append(mAnnotations, spv::OpDecorate, { id, static_cast<std::uint32_t>(decoration) });
            }

            void importSet(std::uint32_t id, std::string_view name)
            {
                std::vector<std::uint32_t> operands{ id };
                const std::vector<std::uint32_t> spelled = spell(name);
                operands.insert(operands.end(), spelled.begin(), spelled.end());
                mImports.push_back(static_cast<std::uint32_t>(operands.size() + 1) << spv::WordCountShift
                    | static_cast<std::uint32_t>(spv::OpExtInstImport));
                mImports.insert(mImports.end(), operands.begin(), operands.end());
            }

            std::vector<std::uint32_t> finish() const
            {
                std::vector<std::uint32_t> words{ spv::MagicNumber, 0x00010600, 0, mNext, 0 };
                const auto add = [&](const std::vector<std::uint32_t>& section) {
                    words.insert(words.end(), section.begin(), section.end());
                };
                add(mCapabilities);
                add(mExtensions);
                add(mImports);
                append(words, spv::OpMemoryModel, { spv::AddressingModelLogical, spv::MemoryModelGLSL450 });
                std::vector<std::uint32_t> entry{ spv::ExecutionModelGLCompute, mMain };
                const std::vector<std::uint32_t> name = spell("main");
                entry.insert(entry.end(), name.begin(), name.end());
                words.push_back(static_cast<std::uint32_t>(entry.size() + 1) << spv::WordCountShift
                    | static_cast<std::uint32_t>(spv::OpEntryPoint));
                words.insert(words.end(), entry.begin(), entry.end());
                add(mModes);
                add(mDebug);
                add(mAnnotations);
                add(mTypes);
                append(words, spv::OpFunction, { mVoid, mMain, spv::FunctionControlMaskNone, mFunctionType });
                append(words, spv::OpLabel, { mLabel });
                add(mBody);
                append(words, spv::OpReturn, {});
                append(words, spv::OpFunctionEnd, {});
                return words;
            }

            const std::map<std::uint32_t, std::string>& names() const { return mNames; }

            std::vector<std::uint32_t> mCapabilities;
            std::vector<std::uint32_t> mExtensions;
            std::vector<std::uint32_t> mImports;
            std::vector<std::uint32_t> mModes;
            std::vector<std::uint32_t> mDebug;
            std::vector<std::uint32_t> mAnnotations;
            std::vector<std::uint32_t> mTypes;
            std::vector<std::uint32_t> mBody;
        };

        struct Decoded
        {
            struct Made
            {
                spv::Op mOp{};
                std::vector<std::uint32_t> mOperands;
            };

            std::uint32_t mBound = 0;
            std::vector<Made> mOrder;
            std::map<std::uint32_t, Made> mDefinitions;
            std::map<std::uint32_t, std::int32_t> mNoContraction;
            std::map<std::uint32_t, float> mConstants;
        };

        Decoded decode(const std::vector<std::uint32_t>& words)
        {
            Decoded decoded;
            decoded.mBound = words.at(3);
            for (std::size_t at = 5; at < words.size();)
            {
                const std::uint32_t count = words[at] >> spv::WordCountShift;
                Decoded::Made made{ static_cast<spv::Op>(words[at] & spv::OpCodeMask),
                    std::vector<std::uint32_t>(words.begin() + static_cast<std::ptrdiff_t>(at) + 1,
                        words.begin() + static_cast<std::ptrdiff_t>(at + count)) };
                at += count;
                decoded.mOrder.push_back(made);

                bool result = false;
                bool type = false;
                spv::HasResultAndType(made.mOp, &result, &type);
                if (made.mOp == spv::OpDecorate && made.mOperands[1] == spv::DecorationNoContraction)
                    ++decoded.mNoContraction[made.mOperands[0]];
                if (made.mOp == spv::OpConstant)
                    decoded.mConstants[made.mOperands[1]] = std::bit_cast<float>(made.mOperands[2]);
                if (result)
                    decoded.mDefinitions[made.mOperands[type ? 1 : 0]] = made;
            }
            return decoded;
        }

        std::string glslName(std::uint32_t which)
        {
            switch (static_cast<GLSLstd450>(which))
            {
                case GLSLstd450Sqrt:
                    return "sqrt";
                case GLSLstd450InverseSqrt:
                    return "inversesqrt";
                case GLSLstd450FAbs:
                    return "abs";
                case GLSLstd450FSign:
                    return "sign";
                case GLSLstd450NMin:
                    return "nmin";
                case GLSLstd450NMax:
                    return "nmax";
                case GLSLstd450NClamp:
                    return "nclamp";
                case GLSLstd450Floor:
                    return "floor";
                case GLSLstd450Trunc:
                    return "trunc";
                case GLSLstd450Atan2:
                    return "atan2";
                case GLSLstd450RoundEven:
                    return "roundeven";
                case GLSLstd450Exp2:
                    return "exp2";
                default:
                    return std::format("glsl{}", which);
            }
        }

        /// What `id` computes, spelled out to the inputs and the constants, so an order is a string to
        /// compare: `add(mul(a.0, b.0), mul(a.1, b.1))`.
        std::string describe(const Decoded& module, const std::map<std::uint32_t, std::string>& names, std::uint32_t id)
        {
            if (const auto named = names.find(id); named != names.end())
                return named->second;
            if (const auto constant = module.mConstants.find(id); constant != module.mConstants.end())
                return std::format("{}", constant->second);

            const auto found = module.mDefinitions.find(id);
            if (found == module.mDefinitions.end())
                return std::format("%{}", id);
            const Decoded::Made& made = found->second;
            const auto at = [&](std::size_t index) { return describe(module, names, made.mOperands.at(index)); };
            const auto call = [&](std::string_view name, std::size_t from) {
                std::string text(name);
                text += '(';
                for (std::size_t index = from; index < made.mOperands.size(); ++index)
                    text += (index == from ? "" : ", ") + at(index);
                return text + ')';
            };

            switch (made.mOp)
            {
                case spv::OpFMul:
                    return call("mul", 2);
                case spv::OpFAdd:
                    return call("add", 2);
                case spv::OpFSub:
                    return call("sub", 2);
                case spv::OpFDiv:
                    return call("div", 2);
                case spv::OpFNegate:
                    return call("neg", 2);
                case spv::OpVectorTimesScalar:
                    return call("scale", 2);
                case spv::OpFOrdLessThan:
                    return call("lt", 2);
                case spv::OpSelect:
                    return call("select", 2);
                case spv::OpCompositeConstruct:
                    return call("vec", 2);
                case spv::OpCompositeExtract:
                {
                    std::string text = at(2);
                    for (std::size_t index = 3; index < made.mOperands.size(); ++index)
                        text += std::format(".{}", made.mOperands[index]);
                    return text;
                }
                case spv::OpExtInst:
                    return call(glslName(made.mOperands.at(3)), 4);
                default:
                    return call(std::format("op{}", static_cast<std::uint32_t>(made.mOp)), 2);
            }
        }

        /// **Every order-free operation becomes the steps `spirvpin.hpp` states, none of them fused.**
        /// One module per operation, on inputs named `a`, `b` and `c` for vectors, `s`, `t` and `u` for
        /// scalars and `m` for a matrix, described back from what the pinning wrote.
        TEST(RtxSpirvPinTest, everyOrderFreeOperationBecomesItsStatedSteps)
        {
            struct Case
            {
                std::string_view mName;
                std::uint32_t (*mBuild)(Writer& writer);
                std::string_view mExpected;
            };

            const std::vector<Case> cases{
                { "dot",
                    [](Writer& w) {
                        return w.op(spv::OpDot, w.mFloat, { w.input(w.mVec3, "a"), w.input(w.mVec3, "b") });
                    },
                    "add(add(mul(a.0, b.0), mul(a.1, b.1)), mul(a.2, b.2))" },
                { "length", [](Writer& w) { return w.glsl(w.mFloat, GLSLstd450Length, { w.input(w.mVec2, "a") }); },
                    "sqrt(add(mul(a.0, a.0), mul(a.1, a.1)))" },
                { "length of a scalar",
                    [](Writer& w) { return w.glsl(w.mFloat, GLSLstd450Length, { w.input(w.mFloat, "s") }); },
                    "abs(s)" },
                { "distance",
                    [](Writer& w) {
                        return w.glsl(w.mFloat, GLSLstd450Distance, { w.input(w.mVec2, "a"), w.input(w.mVec2, "b") });
                    },
                    "sqrt(add(mul(sub(a.0, b.0), sub(a.0, b.0)), mul(sub(a.1, b.1), sub(a.1, b.1))))" },
                { "normalize",
                    [](Writer& w) { return w.glsl(w.mVec2, GLSLstd450Normalize, { w.input(w.mVec2, "a") }); },
                    "vec(mul(a.0, inversesqrt(add(mul(a.0, a.0), mul(a.1, a.1)))), "
                    "mul(a.1, inversesqrt(add(mul(a.0, a.0), mul(a.1, a.1)))))" },
                { "normalize of a scalar",
                    [](Writer& w) { return w.glsl(w.mFloat, GLSLstd450Normalize, { w.input(w.mFloat, "s") }); },
                    "sign(s)" },
                { "cross",
                    [](Writer& w) {
                        return w.glsl(w.mVec3, GLSLstd450Cross, { w.input(w.mVec3, "a"), w.input(w.mVec3, "b") });
                    },
                    "vec(sub(mul(a.1, b.2), mul(a.2, b.1)), sub(mul(a.2, b.0), mul(a.0, b.2)), "
                    "sub(mul(a.0, b.1), mul(a.1, b.0)))" },
                { "mix",
                    [](Writer& w) {
                        return w.glsl(w.mFloat, GLSLstd450FMix,
                            { w.input(w.mFloat, "s"), w.input(w.mFloat, "t"), w.input(w.mFloat, "u") });
                    },
                    "add(mul(s, sub(1, u)), mul(t, u))" },
                { "smoothstep",
                    [](Writer& w) {
                        return w.glsl(w.mFloat, GLSLstd450SmoothStep,
                            { w.input(w.mFloat, "s"), w.input(w.mFloat, "t"), w.input(w.mFloat, "u") });
                    },
                    "mul(mul(nclamp(div(sub(u, s), sub(t, s)), 0, 1), nclamp(div(sub(u, s), sub(t, s)), 0, 1)), "
                    "sub(3, mul(2, nclamp(div(sub(u, s), sub(t, s)), 0, 1))))" },
                { "reflect",
                    [](Writer& w) {
                        return w.glsl(w.mVec2, GLSLstd450Reflect, { w.input(w.mVec2, "a"), w.input(w.mVec2, "b") });
                    },
                    "vec(sub(a.0, mul(mul(2, add(mul(b.0, a.0), mul(b.1, a.1))), b.0)), "
                    "sub(a.1, mul(mul(2, add(mul(b.0, a.0), mul(b.1, a.1))), b.1)))" },
                { "refract",
                    [](Writer& w) {
                        return w.glsl(w.mFloat, GLSLstd450Refract,
                            { w.input(w.mFloat, "s"), w.input(w.mFloat, "t"), w.input(w.mFloat, "u") });
                    },
                    "select(lt(sub(1, mul(mul(u, u), sub(1, mul(mul(t, s), mul(t, s))))), 0), 0, "
                    "sub(mul(u, s), mul(add(mul(u, mul(t, s)), sqrt(nmax(sub(1, mul(mul(u, u), sub(1, mul(mul(t, s), "
                    "mul(t, s))))), 0))), t)))" },
                { "faceforward",
                    [](Writer& w) {
                        return w.glsl(w.mFloat, GLSLstd450FaceForward,
                            { w.input(w.mFloat, "s"), w.input(w.mFloat, "t"), w.input(w.mFloat, "u") });
                    },
                    "select(lt(mul(u, t), 0), s, neg(s))" },
                { "asin", [](Writer& w) { return w.glsl(w.mFloat, GLSLstd450Asin, { w.input(w.mFloat, "s") }); },
                    "atan2(s, sqrt(sub(1, mul(s, s))))" },
                { "acos", [](Writer& w) { return w.glsl(w.mFloat, GLSLstd450Acos, { w.input(w.mFloat, "s") }); },
                    "atan2(sqrt(sub(1, mul(s, s))), s)" },
                { "round, whose halves a compile may take either way",
                    [](Writer& w) { return w.glsl(w.mFloat, GLSLstd450Round, { w.input(w.mFloat, "s") }); },
                    "roundeven(s)" },
                { "min, whose answer to a NaN the F form leaves to the compile",
                    [](Writer& w) {
                        return w.glsl(w.mFloat, GLSLstd450FMin, { w.input(w.mFloat, "s"), w.input(w.mFloat, "t") });
                    },
                    "nmin(s, t)" },
                { "max",
                    [](Writer& w) {
                        return w.glsl(w.mFloat, GLSLstd450FMax, { w.input(w.mFloat, "s"), w.input(w.mFloat, "t") });
                    },
                    "nmax(s, t)" },
                { "clamp",
                    [](Writer& w) {
                        return w.glsl(w.mFloat, GLSLstd450FClamp,
                            { w.input(w.mFloat, "s"), w.input(w.mFloat, "t"), w.input(w.mFloat, "u") });
                    },
                    "nclamp(s, t, u)" },
                { "mod",
                    [](Writer& w) {
                        return w.op(spv::OpFMod, w.mFloat, { w.input(w.mFloat, "s"), w.input(w.mFloat, "t") });
                    },
                    "sub(s, mul(t, floor(div(s, t))))" },
                { "rem",
                    [](Writer& w) {
                        return w.op(spv::OpFRem, w.mFloat, { w.input(w.mFloat, "s"), w.input(w.mFloat, "t") });
                    },
                    "sub(s, mul(t, trunc(div(s, t))))" },
                { "matrix times vector",
                    [](Writer& w) {
                        return w.op(
                            spv::OpMatrixTimesVector, w.mVec2, { w.input(w.mMat2, "m"), w.input(w.mVec2, "a") });
                    },
                    "vec(add(mul(m.0.0, a.0), mul(m.1.0, a.1)), add(mul(m.0.1, a.0), mul(m.1.1, a.1)))" },
                { "vector times matrix",
                    [](Writer& w) {
                        return w.op(
                            spv::OpVectorTimesMatrix, w.mVec2, { w.input(w.mVec2, "a"), w.input(w.mMat2, "m") });
                    },
                    "vec(add(mul(a.0, m.0.0), mul(a.1, m.0.1)), add(mul(a.0, m.1.0), mul(a.1, m.1.1)))" },
                { "matrix times matrix",
                    [](Writer& w) {
                        return w.op(
                            spv::OpMatrixTimesMatrix, w.mMat2, { w.input(w.mMat2, "m"), w.input(w.mMat2, "n") });
                    },
                    "vec(vec(add(mul(m.0.0, n.0.0), mul(m.1.0, n.0.1)), add(mul(m.0.1, n.0.0), mul(m.1.1, n.0.1))), "
                    "vec(add(mul(m.0.0, n.1.0), mul(m.1.0, n.1.1)), add(mul(m.0.1, n.1.0), mul(m.1.1, n.1.1))))" },
            };

            for (const Case& one : cases)
            {
                Writer writer;
                const std::uint32_t result = one.mBuild(writer);
                const Decoded pinned = decode(pinModule(writer.finish()));
                EXPECT_EQ(describe(pinned, writer.names(), result), one.mExpected) << one.mName;
            }
        }

        /// **A multiply stays apart from the add or subtract that reads it**, on either side and for a
        /// vector it scales: a fusion is one rounding where the stated order has two.
        TEST(RtxSpirvPinTest, aMultiplyStaysApartFromTheAddThatReadsIt)
        {
            struct Case
            {
                std::string_view mName;
                std::uint32_t (*mBuild)(Writer& writer);
                std::string_view mExpected;
            };

            const std::vector<Case> cases{
                { "a product and a sum",
                    [](Writer& w) {
                        const std::uint32_t s = w.input(w.mFloat, "s");
                        const std::uint32_t t = w.input(w.mFloat, "t");
                        return w.op(
                            spv::OpFAdd, w.mFloat, { w.op(spv::OpFMul, w.mFloat, { s, t }), w.input(w.mFloat, "u") });
                    },
                    "add(mul(s, t), u)" },
                { "a value less a product",
                    [](Writer& w) {
                        const std::uint32_t u = w.input(w.mFloat, "u");
                        const std::uint32_t product
                            = w.op(spv::OpFMul, w.mFloat, { w.input(w.mFloat, "s"), w.input(w.mFloat, "t") });
                        return w.op(spv::OpFSub, w.mFloat, { u, product });
                    },
                    "sub(u, mul(s, t))" },
                { "a vector scaled and added",
                    [](Writer& w) {
                        const std::uint32_t scaled = w.op(
                            spv::OpVectorTimesScalar, w.mVec2, { w.input(w.mVec2, "a"), w.input(w.mFloat, "s") });
                        return w.op(spv::OpFAdd, w.mVec2, { scaled, w.input(w.mVec2, "b") });
                    },
                    "add(scale(a, s), b)" },
            };

            for (const Case& one : cases)
            {
                Writer writer;
                const std::uint32_t result = one.mBuild(writer);
                const Decoded pinned = decode(pinModule(writer.finish()));
                EXPECT_EQ(describe(pinned, writer.names(), result), one.mExpected) << one.mName;
            }
        }

        /// **Every rounding step is `NoContraction`, once, and the module asks for no extension.** One
        /// of every kind of rounding step the pinning keeps, one of them decorated already, and a
        /// square root beside them that is the device's.
        TEST(RtxSpirvPinTest, everyRoundingStepIsNoContractionOnce)
        {
            Writer writer;
            const std::uint32_t s = writer.input(writer.mFloat, "s");
            const std::uint32_t t = writer.input(writer.mFloat, "t");
            const std::uint32_t a = writer.input(writer.mVec2, "a");
            const std::uint32_t m = writer.input(writer.mMat2, "m");
            const std::uint32_t added = writer.op(spv::OpFAdd, writer.mFloat, { s, t });
            const std::uint32_t taken = writer.op(spv::OpFSub, writer.mFloat, { s, t });
            const std::uint32_t product = writer.op(spv::OpFMul, writer.mFloat, { s, t });
            const std::uint32_t quotient = writer.op(spv::OpFDiv, writer.mFloat, { s, t });
            const std::uint32_t scaled = writer.op(spv::OpVectorTimesScalar, writer.mVec2, { a, s });
            const std::uint32_t matrix = writer.op(spv::OpMatrixTimesScalar, writer.mMat2, { m, s });
            const std::uint32_t outer = writer.op(spv::OpOuterProduct, writer.mMat2, { a, a });
            const std::uint32_t root = writer.glsl(writer.mFloat, GLSLstd450Sqrt, { s });
            writer.decorate(added, spv::DecorationNoContraction);

            const std::vector<std::uint32_t> words = pinModule(writer.finish());
            const Decoded pinned = decode(words);

            const auto decorations = [&](std::uint32_t id) {
                const auto found = pinned.mNoContraction.find(id);
                return found == pinned.mNoContraction.end() ? 0 : found->second;
            };
            for (const std::uint32_t step : { added, taken, product, quotient, scaled, matrix, outer })
                EXPECT_EQ(decorations(step), 1) << describe(pinned, writer.names(), step);
            EXPECT_EQ(decorations(root), 0) << "a square root is the device's and takes no decoration";
            EXPECT_EQ(pinned.mDefinitions.at(root).mOp, spv::OpExtInst);

            std::vector<std::uint32_t> capabilities;
            std::vector<std::string> extensions;
            std::size_t firstType = 0;
            std::size_t lastDecoration = 0;
            for (std::size_t at = 0; at < pinned.mOrder.size(); ++at)
            {
                const Decoded::Made& made = pinned.mOrder[at];
                if (made.mOp == spv::OpCapability)
                    capabilities.push_back(made.mOperands[0]);
                if (made.mOp == spv::OpExtension)
                {
                    std::string text;
                    for (const std::uint32_t word : made.mOperands)
                        for (std::int32_t byte = 0; byte < 4 && ((word >> (8 * byte)) & 0xFFu) != 0; ++byte)
                            text.push_back(static_cast<char>((word >> (8 * byte)) & 0xFFu));
                    extensions.push_back(text);
                }
                if (made.mOp == spv::OpDecorate)
                    lastDecoration = at;
                if (firstType == 0 && made.mOp == spv::OpTypeVoid)
                    firstType = at;
            }
            EXPECT_EQ(capabilities,
                (std::vector<std::uint32_t>{
                    spv::CapabilityShader, spv::CapabilityFloat16, spv::CapabilitySignedZeroInfNanPreserve }));
            EXPECT_EQ(extensions, std::vector<std::string>{});
            EXPECT_LT(lastDecoration, firstType) << "a decoration after the first type is out of SPIR-V's layout";

            std::uint32_t highest = 0;
            for (const auto& [id, made] : pinned.mDefinitions)
                highest = std::max(highest, id);
            EXPECT_GT(pinned.mBound, highest);
        }

        /// **The guard marks what the pinning takes off, and the two together are the pinning.** Every rounding
        /// operation the source left unmarked is `NoContraction` beside the guard's `UserSemantic`; one the source
        /// marked `precise` keeps its own mark and takes no second. Pinned, the guarded module is word for word the
        /// module pinned unguarded. A module older than SPIR-V 1.4, which has no `UserSemantic`, is refused.
        TEST(RtxSpirvPinTest, theGuardIsWhatThePinningTakesOffAndNothingElse)
        {
            Writer writer;
            const std::uint32_t s = writer.input(writer.mFloat, "s");
            const std::uint32_t t = writer.input(writer.mFloat, "t");
            const std::uint32_t u = writer.input(writer.mFloat, "u");
            const std::uint32_t product = writer.op(spv::OpFMul, writer.mFloat, { s, t });
            const std::uint32_t sum = writer.op(spv::OpFAdd, writer.mFloat, { product, u });
            const std::uint32_t precise = writer.op(spv::OpFMul, writer.mFloat, { s, u });
            const std::uint32_t preciseSum = writer.op(spv::OpFAdd, writer.mFloat, { precise, t });
            const std::uint32_t quotient = writer.op(spv::OpFDiv, writer.mFloat, { s, t });
            writer.decorate(precise, spv::DecorationNoContraction);
            const std::vector<std::uint32_t> module = writer.finish();

            const Decoded guarded = decode(guardFloatArithmetic(module));
            std::map<std::uint32_t, std::int32_t> marks;
            for (const Decoded::Made& made : guarded.mOrder)
                if (made.mOp == spv::OpDecorateString && made.mOperands[1] == spv::DecorationUserSemantic)
                    ++marks[made.mOperands[0]];
            for (const std::uint32_t id : { product, sum, preciseSum, quotient })
            {
                EXPECT_EQ(guarded.mNoContraction.at(id), 1) << describe(guarded, writer.names(), id);
                EXPECT_EQ(marks[id], 1) << describe(guarded, writer.names(), id);
            }
            EXPECT_EQ(guarded.mNoContraction.at(precise), 1);
            EXPECT_EQ(marks[precise], 0) << "the source's precise is the source's, and the guard's mark is not on it";

            EXPECT_EQ(pinModule(guardFloatArithmetic(module)), pinModule(module));

            std::vector<std::uint32_t> older = module;
            older[1] = 0x00010300;
            EXPECT_THROW(guardFloatArithmetic(older), std::runtime_error);
        }

        /// **Arithmetic on constants is its value, correctly rounded, and a division by a constant the multiply by its
        /// reciprocal.** Each figure is the float operation itself: `0.1f + 0.2f` is 0x3e99999a, folded again where a
        /// product reads it, and per component in a vector. `x / 3` is `x 0x3eaaaaab`, `1/3` rounded once, and `x / 4`
        /// is `x 0.25`, exactly; `x / (3 + 3)` is `x (1/6)`, its divisor folded first; `0.1f / 3` is folded whole.
        /// What the device may compute otherwise is left to it: a subnormal operand, a division by a subnormal, whose
        /// reciprocal is no normal float, and a NaN.
        TEST(RtxSpirvPinTest, constantArithmeticIsFoldedHereAndADivisionByAConstantIsItsReciprocal)
        {
            Writer writer;
            const auto constant = [&](float value) {
                const std::uint32_t id = writer.fresh();
                writer.raw(writer.mTypes, spv::OpConstant, { writer.mFloat, id, std::bit_cast<std::uint32_t>(value) });
                return id;
            };
            const std::uint32_t tenth = constant(0.1f);
            const std::uint32_t fifth = constant(0.2f);
            const std::uint32_t three = constant(3.0f);
            const std::uint32_t four = constant(4.0f);
            const std::uint32_t tiny = constant(1e-40f);
            const std::uint32_t nan = constant(std::numeric_limits<float>::quiet_NaN());
            const std::uint32_t pair = writer.fresh();
            writer.raw(writer.mTypes, spv::OpConstantComposite, { writer.mVec2, pair, tenth, fifth });
            const std::uint32_t swapped = writer.fresh();
            writer.raw(writer.mTypes, spv::OpConstantComposite, { writer.mVec2, swapped, fifth, tenth });
            const std::uint32_t x = writer.input(writer.mFloat, "x");

            const std::uint32_t sum = writer.op(spv::OpFAdd, writer.mFloat, { tenth, fifth });
            const std::uint32_t chained = writer.op(spv::OpFMul, writer.mFloat, { sum, three });
            const std::uint32_t vector = writer.op(spv::OpFAdd, writer.mVec2, { pair, swapped });
            const std::uint32_t byThree = writer.op(spv::OpFDiv, writer.mFloat, { x, three });
            const std::uint32_t byFour = writer.op(spv::OpFDiv, writer.mFloat, { x, four });
            const std::uint32_t bySix
                = writer.op(spv::OpFDiv, writer.mFloat, { x, writer.op(spv::OpFAdd, writer.mFloat, { three, three }) });
            const std::uint32_t whole = writer.op(spv::OpFDiv, writer.mFloat, { tenth, three });
            const std::uint32_t subnormal = writer.op(spv::OpFAdd, writer.mFloat, { tiny, tenth });
            const std::uint32_t byTiny = writer.op(spv::OpFDiv, writer.mFloat, { x, tiny });
            const std::uint32_t notANumber = writer.op(spv::OpFMul, writer.mFloat, { nan, tenth });
            // A constant a rewrite makes is one the folding reads too: `mix(x, y, a)` is
            // `x (1 - a) + y a`, its 1 the rewrite's.
            const std::uint32_t mixed = writer.glsl(writer.mFloat, GLSLstd450FMix, { tenth, fifth, three });

            const Decoded pinned = decode(pinModule(writer.finish()));
            const auto copied = [&](std::uint32_t id) -> std::vector<float> {
                const Decoded::Made& made = pinned.mDefinitions.at(id);
                if (made.mOp != spv::OpCopyObject)
                    return {};
                const Decoded::Made& source = pinned.mDefinitions.at(made.mOperands[2]);
                if (source.mOp == spv::OpConstant)
                    return { std::bit_cast<float>(source.mOperands[2]) };
                std::vector<float> components;
                for (std::size_t at = 2; at < source.mOperands.size(); ++at)
                    components.push_back(pinned.mConstants.at(source.mOperands[at]));
                return components;
            };

            constexpr float sTenthAndFifth = 0.1f + 0.2f;
            static_assert(std::bit_cast<std::uint32_t>(sTenthAndFifth) == 0x3e99999au);
            EXPECT_EQ(copied(sum), std::vector<float>{ sTenthAndFifth });
            EXPECT_EQ(copied(chained), std::vector<float>{ sTenthAndFifth * 3.0f });
            EXPECT_EQ(copied(vector), (std::vector<float>{ sTenthAndFifth, 0.2f + 0.1f }));
            EXPECT_EQ(copied(whole), std::vector<float>{ 0.1f / 3.0f });

            for (const auto& [quotient, reciprocal] : { std::pair(byThree, 0x3eaaaaabu), std::pair(byFour, 0x3e800000u),
                     std::pair(bySix, std::bit_cast<std::uint32_t>(1.0f / 6.0f)) })
            {
                const Decoded::Made& made = pinned.mDefinitions.at(quotient);
                ASSERT_EQ(made.mOp, spv::OpFMul) << describe(pinned, writer.names(), quotient);
                EXPECT_EQ(made.mOperands[2], x);
                EXPECT_EQ(std::bit_cast<std::uint32_t>(pinned.mConstants.at(made.mOperands[3])), reciprocal);
            }

            EXPECT_EQ(copied(mixed), std::vector<float>{ 0.1f * (1.0f - 3.0f) + 0.2f * 3.0f })
                << "a mix of constants is the steps the pinning states, each folded";

            EXPECT_EQ(pinned.mDefinitions.at(subnormal).mOp, spv::OpFAdd) << "a subnormal is the device's to flush";
            EXPECT_EQ(pinned.mDefinitions.at(byTiny).mOp, spv::OpFDiv)
                << "the reciprocal of a subnormal is no normal float";
            EXPECT_EQ(pinned.mDefinitions.at(notANumber).mOp, spv::OpFMul) << "a NaN's bits are the device's";
        }

        /// A rewrite that needs `GLSL.std.450` in a module that does not import it imports it: `mod`
        /// takes a floor, and the set is declared once, among the imports.
        TEST(RtxSpirvPinTest, aRewriteThatNeedsTheGlslSetImportsIt)
        {
            Writer writer(false);
            const std::uint32_t result = writer.op(
                spv::OpFMod, writer.mFloat, { writer.input(writer.mFloat, "s"), writer.input(writer.mFloat, "t") });

            const Decoded pinned = decode(pinModule(writer.finish()));
            EXPECT_EQ(describe(pinned, writer.names(), result), "sub(s, mul(t, floor(div(s, t))))");

            std::size_t imports = 0;
            std::size_t memoryModel = 0;
            std::size_t lastImport = 0;
            for (std::size_t at = 0; at < pinned.mOrder.size(); ++at)
            {
                if (pinned.mOrder[at].mOp == spv::OpExtInstImport)
                {
                    ++imports;
                    lastImport = at;
                }
                if (pinned.mOrder[at].mOp == spv::OpMemoryModel)
                    memoryModel = at;
            }
            EXPECT_EQ(imports, 1u);
            EXPECT_LT(lastImport, memoryModel) << "an import after the memory model is out of SPIR-V's layout";
        }

        /// **A module with nothing to pin comes back as it was but for its float environment**: integer arithmetic, a
        /// square root and an exponential are left to the device. It gains the preservation of signed zeros,
        /// infinities and NaNs, at its one entry point for both float widths it declares, and the capability for it,
        /// written by hand here and compared word for word.
        TEST(RtxSpirvPinTest, aModuleWithNothingToPinComesBackAsItWasButForItsFloatEnvironment)
        {
            Writer writer;
            const std::uint32_t s = writer.input(writer.mFloat, "s");
            writer.glsl(writer.mFloat, GLSLstd450Exp2, { writer.glsl(writer.mFloat, GLSLstd450Sqrt, { s }) });
            writer.op(spv::OpFNegate, writer.mFloat, { s });
            const std::vector<std::uint32_t> module = writer.finish();

            Writer expected = writer;
            expected.raw(expected.mCapabilities, spv::OpCapability, { spv::CapabilitySignedZeroInfNanPreserve });
            expected.raw(expected.mModes, spv::OpExecutionMode,
                { expected.mMain, spv::ExecutionModeSignedZeroInfNanPreserve, 16 });
            expected.raw(expected.mModes, spv::OpExecutionMode,
                { expected.mMain, spv::ExecutionModeSignedZeroInfNanPreserve, 32 });
            EXPECT_EQ(pinModule(module), expected.finish());

            // **A module that asks for it already gets no second one**: the 32-bit width it declared
            // stays as it was, and only the 16-bit one and the capability are added.
            Writer asking = writer;
            asking.raw(
                asking.mModes, spv::OpExecutionMode, { asking.mMain, spv::ExecutionModeSignedZeroInfNanPreserve, 32 });
            Writer answered = asking;
            answered.raw(answered.mCapabilities, spv::OpCapability, { spv::CapabilitySignedZeroInfNanPreserve });
            answered.raw(answered.mModes, spv::OpExecutionMode,
                { answered.mMain, spv::ExecutionModeSignedZeroInfNanPreserve, 16 });
            EXPECT_EQ(pinModule(asking.finish()), answered.finish());
        }

        /// **A module that uses a subgroup operation reconverges maximally at its entry point**, and names the
        /// extension once, after the module's own extensions; a module that names both already gets neither again,
        /// and one with no subgroup capability (the test above) gets neither at all. Written by hand and compared
        /// word for word.
        TEST(RtxSpirvPinTest, aModuleThatUsesASubgroupOperationReconvergesMaximally)
        {
            Writer writer;
            writer.raw(writer.mCapabilities, spv::OpCapability, { spv::CapabilityGroupNonUniformBallot });
            const std::vector<std::uint32_t> named = spell("SPV_KHR_storage_buffer_storage_class");
            writer.mExtensions.push_back(static_cast<std::uint32_t>(named.size() + 1) << spv::WordCountShift
                | static_cast<std::uint32_t>(spv::OpExtension));
            writer.mExtensions.insert(writer.mExtensions.end(), named.begin(), named.end());
            writer.op(spv::OpFNegate, writer.mFloat, { writer.input(writer.mFloat, "s") });

            // What the pinning adds to `from`: the preservation's capability and modes, the extension, and the mode.
            const auto pinnedOf = [](Writer from) {
                from.raw(from.mCapabilities, spv::OpCapability, { spv::CapabilitySignedZeroInfNanPreserve });
                const std::vector<std::uint32_t> reconvergence = spell("SPV_KHR_maximal_reconvergence");
                from.mExtensions.push_back(static_cast<std::uint32_t>(reconvergence.size() + 1) << spv::WordCountShift
                    | static_cast<std::uint32_t>(spv::OpExtension));
                from.mExtensions.insert(from.mExtensions.end(), reconvergence.begin(), reconvergence.end());
                from.raw(
                    from.mModes, spv::OpExecutionMode, { from.mMain, spv::ExecutionModeSignedZeroInfNanPreserve, 16 });
                from.raw(
                    from.mModes, spv::OpExecutionMode, { from.mMain, spv::ExecutionModeSignedZeroInfNanPreserve, 32 });
                from.raw(from.mModes, spv::OpExecutionMode, { from.mMain, spv::ExecutionModeMaximallyReconvergesKHR });
                return from;
            };
            const Writer expected = pinnedOf(writer);
            const std::vector<std::uint32_t> pinned = pinModule(writer.finish());
            EXPECT_EQ(pinned, expected.finish());
            EXPECT_EQ(pinModule(pinned), pinned) << "a pinned module pinned again";

            // **And a driver that fails on the two together is handed a ray-query module without the mode**: this
            // module traces none and is handed as it is; with the capability, the mode alone goes.
            EXPECT_EQ(withoutRayQueryReconvergence(pinned), pinned) << "a module that traces no ray lost its mode";
            Writer tracing = writer;
            tracing.raw(tracing.mCapabilities, spv::OpCapability, { spv::CapabilityRayQueryKHR });
            const Writer tracingExpected = pinnedOf(tracing);
            const std::vector<std::uint32_t> tracingPinned = pinModule(tracing.finish());
            ASSERT_EQ(tracingPinned, tracingExpected.finish());
            Writer unreconverged = tracingExpected;
            unreconverged.mModes.resize(unreconverged.mModes.size() - 3);
            EXPECT_EQ(withoutRayQueryReconvergence(tracingPinned), unreconverged.finish());
        }

        /// **What cannot be pinned stops the build, and says what it is.** One module per refusal,
        /// and a module that is not one.
        TEST(RtxSpirvPinTest, whatCannotBePinnedIsRefusedByName)
        {
            struct Case
            {
                std::string_view mName;
                void (*mBuild)(Writer& writer);
                std::string_view mSaid;
            };

            const std::vector<Case> cases{
                { "a derivative", [](Writer& w) { w.op(spv::OpDPdx, w.mFloat, { w.input(w.mFloat, "s") }); },
                    "OpDPdx" },
                { "a subgroup sum",
                    [](Writer& w) {
                        w.op(spv::OpGroupNonUniformFAdd, w.mFloat,
                            { 3, spv::GroupOperationReduce, w.input(w.mFloat, "s") });
                    },
                    "OpGroupNonUniformFAdd" },
                { "a subgroup minimum, which no rule names",
                    [](Writer& w) {
                        w.op(spv::OpGroupNonUniformFMin, w.mFloat,
                            { 3, spv::GroupOperationReduce, w.input(w.mFloat, "s") });
                    },
                    "OpGroupNonUniformFMin" },
                { "a float atomic maximum, which no rule names",
                    [](Writer& w) {
                        w.op(spv::OpAtomicFMaxEXT, w.mFloat, { w.input(w.mFloat, "p"), 1, 0, w.input(w.mFloat, "s") });
                    },
                    "OpAtomicFMaxEXT" },
                { "a relaxed member",
                    [](Writer& w) {
                        w.raw(w.mAnnotations, spv::OpMemberDecorate, { w.fresh(), 0, spv::DecorationRelaxedPrecision });
                    },
                    "relaxed precision" },
                { "a relaxed precision",
                    [](Writer& w) {
                        w.decorate(w.op(spv::OpFAdd, w.mFloat, { w.input(w.mFloat, "s"), w.input(w.mFloat, "t") }),
                            spv::DecorationRelaxedPrecision);
                    },
                    "relaxed precision" },
                { "a fast-math mode",
                    [](Writer& w) {
                        const std::uint32_t sum
                            = w.op(spv::OpFAdd, w.mFloat, { w.input(w.mFloat, "s"), w.input(w.mFloat, "t") });
                        w.raw(w.mAnnotations, spv::OpDecorate, { sum, spv::DecorationFPFastMathMode, 0x10000 });
                    },
                    "fast-math mode" },
                { "a fast-math default",
                    [](Writer& w) {
                        w.raw(w.mModes, spv::OpExecutionModeId,
                            { w.mMain, spv::ExecutionModeFPFastMathDefault, w.mFloat, 1 });
                    },
                    "fast-math default" },
                { "a rounding mode",
                    [](Writer& w) {
                        w.raw(w.mModes, spv::OpExecutionMode, { w.mMain, spv::ExecutionModeRoundingModeRTZ, 32 });
                    },
                    "float environment" },
                { "a flushed denormal",
                    [](Writer& w) {
                        w.raw(w.mModes, spv::OpExecutionMode, { w.mMain, spv::ExecutionModeDenormFlushToZero, 32 });
                    },
                    "float environment" },
                { "a rounding mode on one result",
                    [](Writer& w) {
                        const std::uint32_t sum
                            = w.op(spv::OpFAdd, w.mFloat, { w.input(w.mFloat, "s"), w.input(w.mFloat, "t") });
                        w.raw(w.mAnnotations, spv::OpDecorate, { sum, spv::DecorationFPRoundingMode, 1 });
                    },
                    "rounding mode" },
                { "an implicit level of detail",
                    [](Writer& w) {
                        w.op(spv::OpImageSampleImplicitLod, w.mVec2,
                            { w.input(w.mFloat, "image"), w.input(w.mVec2, "uv") });
                    },
                    "OpImageSampleImplicitLod" },
                { "another extended set",
                    [](Writer& w) {
                        const std::uint32_t set = w.fresh();
                        w.importSet(set, "SPV_AMD_shader_trinary_minmax");
                        w.op(spv::OpExtInst, w.mFloat, { set, 1, w.input(w.mFloat, "s") });
                    },
                    "neither GLSL.std.450 nor non-semantic" },
                { "an explicit fma",
                    [](Writer& w) {
                        w.glsl(w.mFloat, GLSLstd450Fma,
                            { w.input(w.mFloat, "s"), w.input(w.mFloat, "t"), w.input(w.mFloat, "u") });
                    },
                    "SPV_KHR_fma" },
                { "the capability to fuse",
                    [](Writer& w) { w.raw(w.mCapabilities, spv::OpCapability, { spv::CapabilityFMAKHR }); },
                    "SPV_KHR_fma" },
                { "a determinant",
                    [](Writer& w) { w.glsl(w.mFloat, GLSLstd450Determinant, { w.input(w.mMat2, "m") }); },
                    "OpExtInst 33" },
                { "the reserved instruction 47",
                    [](Writer& w) {
                        w.glsl(w.mFloat, GLSLstd450IMix,
                            { w.input(w.mFloat, "s"), w.input(w.mFloat, "t"), w.input(w.mFloat, "u") });
                    },
                    "not one the set defines" },
                { "an opcode newer than the headers",
                    [](Writer& w) { w.op(static_cast<spv::Op>(0xFFFF), w.mFloat, {}); },
                    "newer than the SPIR-V headers" },
                { "a constant cut short of its result",
                    [](Writer& w) { w.raw(w.mTypes, spv::OpConstant, { w.mFloat }); },
                    "OpConstant is missing its operand 1" },
            };

            for (const Case& one : cases)
            {
                Writer writer;
                one.mBuild(writer);
                try
                {
                    pinModule(writer.finish());
                    ADD_FAILURE() << one.mName << " was pinned";
                }
                catch (const std::runtime_error& refused)
                {
                    EXPECT_NE(std::string(refused.what()).find(one.mSaid), std::string::npos)
                        << one.mName << ": " << refused.what();
                }
            }

            // **An instruction cut short is refused by the two passes beside the pinning too**, which read a module's
            // words where they stand: a sum with no result to guard, and a capability that names none.
            Writer sumless;
            sumless.raw(sumless.mBody, spv::OpFAdd, { sumless.mFloat });
            Writer nameless;
            nameless.raw(nameless.mCapabilities, spv::OpCapability, {});
            struct Pass
            {
                std::string_view mName;
                std::vector<std::uint32_t> (*mRun)(std::span<const std::uint32_t> module);
                std::vector<std::uint32_t> mModule;
            };
            for (const Pass& pass : { Pass{ "the guard", &guardFloatArithmetic, sumless.finish() },
                     Pass{ "the reconvergence", &withoutRayQueryReconvergence, nameless.finish() } })
            {
                try
                {
                    pass.mRun(pass.mModule);
                    ADD_FAILURE() << pass.mName << " read an instruction cut short";
                }
                catch (const Rtx::InputError& refused)
                {
                    EXPECT_NE(std::string_view(refused.what()).find("operands and none at"), std::string_view::npos)
                        << pass.mName << ": " << refused.what();
                }
            }

            // The last instruction, `OpFunctionEnd`, claiming a word the module does not have.
            std::vector<std::uint32_t> cut = Writer().finish();
            cut.back() = 2u << spv::WordCountShift | static_cast<std::uint32_t>(spv::OpFunctionEnd);
            EXPECT_THROW(pinModule(cut), std::runtime_error) << "an instruction that runs past the module";

            std::vector<std::uint32_t> swapped = Writer().finish();
            swapped[0] = 0x03022307;
            EXPECT_THROW(pinModule(swapped), std::runtime_error) << "a module in the other byte order";
        }
    }
}
