#include "guipass.hpp"

#include <array>
#include <bit>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include <volk.h>

#include <components/rtx/renderer/guirenderer.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/pipeline/shadercode.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>
#include <components/rtxvulkan/shaders/shared/gui.h>

namespace Rtx
{
    namespace
    {
        constexpr std::array<std::string_view, 2> sModules{ "gui.vert.spv", "gui.frag.spv" };

        constexpr std::array<VkDescriptorSetLayoutBinding, 1> sBindings{
            VkDescriptorSetLayoutBinding{ Shaders::GUI_BIND_TEXTURE, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
        };

        constexpr std::array<VkVertexInputBindingDescription, 1> sVertexBindings{
            VkVertexInputBindingDescription{ 0, sizeof(GuiVertex), VK_VERTEX_INPUT_RATE_VERTEX },
        };

        constexpr std::array<VkVertexInputAttributeDescription, 3> sVertexAttributes{
            VkVertexInputAttributeDescription{
                Shaders::GUI_ATTRIBUTE_POSITION, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GuiVertex, mX) },
            VkVertexInputAttributeDescription{
                Shaders::GUI_ATTRIBUTE_COLOUR, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(GuiVertex, mColour) },
            VkVertexInputAttributeDescription{
                Shaders::GUI_ATTRIBUTE_TEXCOORD, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GuiVertex, mU) }
        };

        constexpr std::array<std::uint32_t, Shaders::GUI_SPEC_COUNT> specializationFor(
            const bool premultiplied, const bool isPicture, const bool isHdr, const float paperWhiteNits)
        {
            std::array<std::uint32_t, Shaders::GUI_SPEC_COUNT> words{};
            words[Shaders::GUI_SPEC_PREMULTIPLIED] = premultiplied ? 1u : 0u;
            words[Shaders::GUI_SPEC_IS_PICTURE] = isPicture ? 1u : 0u;
            words[Shaders::GUI_SPEC_IS_HDR] = isHdr ? 1u : 0u;
            words[Shaders::GUI_SPEC_PAPER_WHITE_NITS] = std::bit_cast<std::uint32_t>(paperWhiteNits);
            return words;
        }

        GraphicsPipeline<NoConstants> makePipeline(const Device& device, ShaderCode& code, const PipelineLayout& layout,
            Blend blend, AlphaForm source, bool isPicture, bool isHdr, float paperWhiteNits)
        {
            const bool premultiplied = source == AlphaForm::Premultiplied;
            const std::array<std::uint32_t, Shaders::GUI_SPEC_COUNT> specialization
                = specializationFor(premultiplied, isPicture, isHdr, paperWhiteNits);
            return GraphicsPipeline<NoConstants>(device, code,
                GraphicsPipelineSpec{
                    .mLayout = layout,
                    .mVertexBindings = sVertexBindings,
                    .mVertexAttributes = sVertexAttributes,
                    .mColourFormat = PresentTarget::sShownFormat,
                    .mBlend = blend,
                    .mSource = source,
                    .mSpecialization = specialization,
                    .mVertexModule = sModules[0],
                    .mFragmentModule = sModules[1],
                    .mName = isPicture             ? "gui picture"
                        : blend == Blend::None     ? "gui replace"
                        : blend == Blend::Additive ? (premultiplied ? "gui additive premultiplied" : "gui additive")
                                                   : (premultiplied ? "gui premultiplied" : "gui"),
                });
        }
    }

    GuiPass::PipelineSet::PipelineSet(const Device& device, ShaderCode& code, const PipelineLayout& layout,
        const bool isHdr, const float paperWhiteNits)
        : mPicture(makePipeline(device, code, layout, Blend::None, AlphaForm::Straight, true, isHdr, paperWhiteNits))
        , mReplace(makePipeline(device, code, layout, Blend::None, AlphaForm::Straight, false, isHdr, paperWhiteNits))
        , mOver(makePipeline(device, code, layout, Blend::Over, AlphaForm::Straight, false, isHdr, paperWhiteNits))
        , mAdditive(
              makePipeline(device, code, layout, Blend::Additive, AlphaForm::Straight, false, isHdr, paperWhiteNits))
        , mOverPremultiplied(
              makePipeline(device, code, layout, Blend::Over, AlphaForm::Premultiplied, false, isHdr, paperWhiteNits))
        , mAdditivePremultiplied(makePipeline(
              device, code, layout, Blend::Additive, AlphaForm::Premultiplied, false, isHdr, paperWhiteNits))
    {
    }

    GuiPass::GuiPass(const Device& device)
        : mDevice(device)
        , mLayout(graphicsLayout<NoConstants>(device, sBindings))
        , mSdr([&] {
            ShaderCode code(device, sModules);
            return PipelineSet(device, code, mLayout, false, 203.0f);
        }())
        , mSampler(makeTargetSampler(device.getGraveyard(), "gui"))
    {
        ShaderCode code(device, sModules);
        mHdr.emplace(device, code, mLayout, true, mHdrPaperWhiteNits);
    }

    const GraphicsPipeline<NoConstants>& GuiPass::pipelineFor(
        const GuiDraw& draw, const bool isPicture, const bool isHdr) const
    {
        const PipelineSet& set = isHdr ? *mHdr : mSdr;

        if (isPicture)
            return set.mPicture;

        if (draw.mBlend == Blend::None)
            return set.mReplace;

        if (draw.mSource == AlphaForm::Premultiplied)
            return draw.mBlend == Blend::Additive ? set.mAdditivePremultiplied : set.mOverPremultiplied;

        return draw.mBlend == Blend::Additive ? set.mAdditive : set.mOver;
    }

    void GuiPass::record(VkCommandBuffer commands, const Image& target, const Buffer& vertices,
        std::span<const GuiDraw> draws, const bool isHdr, const float paperWhiteNits) const
    {
        assert(!draws.empty() && "an interface drawn over no picture");
        assert(draws.front().mBlend == Blend::None && "an interface drawn over no picture");

        if (isHdr && paperWhiteNits > 0.0f && paperWhiteNits != mHdrPaperWhiteNits)
        {
            mHdrPaperWhiteNits = paperWhiteNits;
            ShaderCode code(mDevice, sModules);
            mHdr.emplace(mDevice, code, mLayout, true, mHdrPaperWhiteNits);
        }

        beginDrawingOver(commands, target, ClipUp::Up, Underneath::Replaced);

        const VkBuffer handle = vertices.getHandle();
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &handle, &offset);
        vertices.nameForNext();

        const Pipeline* bound = nullptr;
        bool isFirst = true;

        for (const GuiDraw& draw : draws)
        {
            const GraphicsPipeline<NoConstants>& pipeline = pipelineFor(draw, isFirst, isHdr);
            isFirst = false;
            if (&pipeline != bound)
            {
                bind(commands, pipeline);
                bound = &pipeline;
            }

            DescriptorWrites texture(pipeline);
            texture.image(
                Shaders::GUI_BIND_TEXTURE, VkDescriptorImageInfo{ mSampler.get(), draw.mTexture, draw.mLayout });
            pushDescriptors(commands, pipeline, texture);
            vkCmdDraw(commands, draw.mVertexCount, 1, draw.mFirstVertex, 0);
        }

        vkCmdEndRendering(commands);
    }
}
