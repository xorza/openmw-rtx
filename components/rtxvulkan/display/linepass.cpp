#include "linepass.hpp"

#include <array>
#include <cassert>
#include <cstddef>
#include <string_view>

#include <volk.h>

#include <components/rtx/frame/debuglines.hpp>
#include <components/rtx/renderer/channel.hpp>
#include <components/rtx/renderer/framezone.hpp>
#include <components/rtxvulkan/device/diagnostics/gputimer.hpp>
#include <components/rtxvulkan/device/memory/buffer.hpp>
#include <components/rtxvulkan/device/memory/image.hpp>
#include <components/rtxvulkan/frame/gbuffer.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/pipeline/shadercode.hpp>

#include "tonepass.hpp"

namespace Rtx
{
    namespace
    {
        /// The two stages both pipelines of the pass run.
        constexpr std::array<std::string_view, 2> sModules{ "line.vert.spv", "line.frag.spv" };

        /// The trace's surface channel, whose distance every fragment reads.
        constexpr std::array<VkDescriptorSetLayoutBinding, 1> sBindings{
            VkDescriptorSetLayoutBinding{ Shaders::LINE_BIND_SURFACE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1,
                VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
        };

        constexpr std::array<VkVertexInputBindingDescription, 1> sVertexBindings{
            VkVertexInputBindingDescription{ 0, sizeof(DebugVertex), VK_VERTEX_INPUT_RATE_VERTEX },
        };

        constexpr std::array<VkVertexInputAttributeDescription, 2> sVertexAttributes{
            VkVertexInputAttributeDescription{
                Shaders::LINE_ATTRIBUTE_POSITION, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(DebugVertex, mPosition) },
            VkVertexInputAttributeDescription{
                Shaders::LINE_ATTRIBUTE_COLOUR, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(DebugVertex, mColour) }
        };

        /// The pipeline that draws `topology` over the shown frame.
        GraphicsPipelineSpec describePipeline(
            const PipelineLayout& layout, VkFormat target, VkPrimitiveTopology topology)
        {
            return GraphicsPipelineSpec{
                .mLayout = layout,
                .mVertexBindings = sVertexBindings,
                .mVertexAttributes = sVertexAttributes,
                .mColourFormat = target,
                .mBlend = Blend::Over,
                .mTopology = topology,
                .mVertexModule = sModules[0],
                .mFragmentModule = sModules[1],
                .mName = topology == VK_PRIMITIVE_TOPOLOGY_LINE_LIST ? "debug lines" : "debug triangles",
            };
        }
    }

    LinePass::LinePass(const Device& device, const VkFormat target)
        : LinePass(device, target, ShaderCode(device, sModules))
    {
    }

    LinePass::LinePass(const Device& device, const VkFormat target, ShaderCode&& code)
        : mTarget(target)
        , mLayout(graphicsLayout<Shaders::LineConstants>(device, sBindings))
        , mLines(device, code, describePipeline(mLayout, target, VK_PRIMITIVE_TOPOLOGY_LINE_LIST))
        , mTriangles(device, code, describePipeline(mLayout, target, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST))
    {
    }

    void LinePass::record(const VkCommandBuffer commands, const Lines& what, GpuTimer* timer) const
    {
        const Image& target = what.mTarget;
        const Image& surface = what.mSurface;
        const Shaders::LineConstants& constants = what.mConstants;
        const Buffer& vertices = what.mVertices;
        const std::uint32_t lineCount = what.mLineCount;
        const std::uint32_t triangleCount = what.mTriangleCount;

        assert(constants.mExtent.x() == target.getWidth() && constants.mExtent.y() == target.getHeight()
            && "lines on a grid other than the target's");
        assert(channelWidth(Channel::Surface, constants.mTraced.x()) == surface.getWidth()
            && constants.mTraced.y() == surface.getHeight() && "a traced extent other than the surface channel's");

        if (lineCount == 0 && triangleCount == 0)
            return;

        const GpuZone timed(timer, commands, FrameZone::Lines);

        // `line.vert` writes Vulkan's own clip space, `+Y` down as the picture is indexed.
        beginDrawingOver(commands, target, ClipUp::Down, Underneath::Kept);

        const VkBuffer bound = vertices.getHandle();
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &bound, &offset);
        vertices.nameForNext();

        // Each pipeline is handed the set and the block again: a push is only defined against
        // the layout in force, and the two layouts are the same in everything but the handle.
        const auto draw
            = [&](const GraphicsPipeline<Shaders::LineConstants>& pipeline, std::uint32_t first, std::uint32_t count) {
                  if (count == 0)
                      return;

                  DescriptorWrites traced(pipeline);
                  traced.image(Shaders::LINE_BIND_SURFACE, surface.describeStorage());

                  bind(commands, pipeline);
                  pushDescriptors(commands, pipeline, traced);
                  pipeline.push(commands, constants);
                  vkCmdDraw(commands, count, 1, first, 0);
              };

        draw(mLines, 0, lineCount);
        draw(mTriangles, lineCount, triangleCount);

        vkCmdEndRendering(commands);
    }
}
