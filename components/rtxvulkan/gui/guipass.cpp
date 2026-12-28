#include "guipass.hpp"

#include <array>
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
#include <components/rtxvulkan/shaders/shared/gui.h>

namespace Rtx
{
    namespace
    {
        /// The two stages every pipeline of the pass runs.
        constexpr std::array<std::string_view, 2> sModules{ "gui.vert.spv", "gui.frag.spv" };

        /// One texture, pushed per batch. Nothing else: a GUI vertex carries its own colour and
        /// its own position, and there is no transform to hand down.
        constexpr std::array<VkDescriptorSetLayoutBinding, 1> sBindings{
            VkDescriptorSetLayoutBinding{ Shaders::GUI_BIND_TEXTURE, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
        };

        constexpr std::array<VkVertexInputBindingDescription, 1> sVertexBindings{
            VkVertexInputBindingDescription{ 0, sizeof(GuiVertex), VK_VERTEX_INPUT_RATE_VERTEX },
        };

        /// The colour is four bytes read as a normalised vector by the hardware, which is what
        /// makes MyGUI's own packing free to consume: `ColourABGR` puts red in the low byte, which
        /// is what `R8G8B8A8_UNORM` reads first.
        constexpr std::array<VkVertexInputAttributeDescription, 3> sVertexAttributes{
            VkVertexInputAttributeDescription{
                Shaders::GUI_ATTRIBUTE_POSITION, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(GuiVertex, mX) },
            VkVertexInputAttributeDescription{
                Shaders::GUI_ATTRIBUTE_COLOUR, 0, VK_FORMAT_R8G8B8A8_UNORM, offsetof(GuiVertex, mColour) },
            VkVertexInputAttributeDescription{
                Shaders::GUI_ATTRIBUTE_TEXCOORD, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(GuiVertex, mU) }
        };

        /// `gui.frag`'s table, which says the texture's `AlphaForm`.
        constexpr std::array<std::uint32_t, Shaders::GUI_SPEC_COUNT> specializationFor(const bool premultiplied)
        {
            std::array<std::uint32_t, Shaders::GUI_SPEC_COUNT> words{};
            words[Shaders::GUI_SPEC_PREMULTIPLIED] = premultiplied ? 1u : 0u;
            return words;
        }

        constexpr std::array<std::uint32_t, Shaders::GUI_SPEC_COUNT> sStraight = specializationFor(false);
        constexpr std::array<std::uint32_t, Shaders::GUI_SPEC_COUNT> sPremultiplied = specializationFor(true);

        /// The pipeline that draws into the shown frame by `blend`, of a texture whose alpha stands as `source`.
        GraphicsPipelineSpec describePipeline(
            const PipelineLayout& layout, VkFormat target, Blend blend, AlphaForm source)
        {
            const bool premultiplied = source == AlphaForm::Premultiplied;
            return GraphicsPipelineSpec{
                .mLayout = layout,
                .mVertexBindings = sVertexBindings,
                .mVertexAttributes = sVertexAttributes,
                .mColourFormat = target,
                .mBlend = blend,
                .mSource = source,
                .mSpecialization = premultiplied ? sPremultiplied : sStraight,
                .mVertexModule = sModules[0],
                .mFragmentModule = sModules[1],
                .mName = blend == Blend::None  ? "gui picture"
                    : blend == Blend::Additive ? (premultiplied ? "gui additive premultiplied" : "gui additive")
                                               : (premultiplied ? "gui premultiplied" : "gui"),
            };
        }
    }

    GuiPass::GuiPass(const Device& device, const VkFormat target)
        : GuiPass(device, target, ShaderCode(device, sModules))
    {
    }

    GuiPass::GuiPass(const Device& device, const VkFormat target, ShaderCode&& code)
        : mTarget(target)
        , mLayout(graphicsLayout<NoConstants>(device, sBindings))
        , mReplace(device, code, describePipeline(mLayout, target, Blend::None, AlphaForm::Straight))
        , mOver(device, code, describePipeline(mLayout, target, Blend::Over, AlphaForm::Straight))
        , mAdditive(device, code, describePipeline(mLayout, target, Blend::Additive, AlphaForm::Straight))
        , mOverPremultiplied(device, code, describePipeline(mLayout, target, Blend::Over, AlphaForm::Premultiplied))
        , mAdditivePremultiplied(
              device, code, describePipeline(mLayout, target, Blend::Additive, AlphaForm::Premultiplied))
        , mSampler(makeTargetSampler(device.getGraveyard(), "gui"))
    {
    }

    const GraphicsPipeline<NoConstants>& GuiPass::pipelineFor(const GuiDraw& draw) const
    {
        if (draw.mBlend == Blend::None)
            return mReplace;

        if (draw.mSource == AlphaForm::Premultiplied)
            return draw.mBlend == Blend::Additive ? mAdditivePremultiplied : mOverPremultiplied;

        return draw.mBlend == Blend::Additive ? mAdditive : mOver;
    }

    void GuiPass::record(
        VkCommandBuffer commands, const Image& target, const Buffer& vertices, std::span<const GuiDraw> draws) const
    {
        assert(!draws.empty() && "an interface drawn over no picture");
        assert(draws.front().mBlend == Blend::None && "an interface drawn over no picture");

        // MyGUI computes its vertices for a clip space with +Y up, which is OpenGL's.
        beginDrawingOver(commands, target, ClipUp::Up, Underneath::Replaced);

        // Named by hand, because a vertex buffer is bound by handle and not handed out as an
        // address or a descriptor.
        const VkBuffer handle = vertices.getHandle();
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &handle, &offset);
        vertices.nameForNext();

        const Pipeline* bound = nullptr;

        for (const GuiDraw& draw : draws)
        {
            const GraphicsPipeline<NoConstants>& pipeline = pipelineFor(draw);
            if (&pipeline != bound)
            {
                bind(commands, pipeline);
                bound = &pipeline;
            }

            // Against the layout of the pipeline that is bound: the five are identical, but a push
            // is only defined against the one in force.
            DescriptorWrites texture(pipeline);
            texture.image(
                Shaders::GUI_BIND_TEXTURE, VkDescriptorImageInfo{ mSampler.get(), draw.mTexture, draw.mLayout });
            pushDescriptors(commands, pipeline, texture);
            vkCmdDraw(commands, draw.mVertexCount, 1, draw.mFirstVertex, 0);
        }

        vkCmdEndRendering(commands);
    }
}
