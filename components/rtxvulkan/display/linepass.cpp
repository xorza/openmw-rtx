#include "linepass.hpp"

#include <algorithm>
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

#include "debugmeshes.hpp"
#include "tonepass.hpp"

namespace RtxVulkan {
namespace {
constexpr std::string_view sLineVertex = "wideline.vert.spv";
constexpr std::string_view sTriangleVertex = "line.vert.spv";
constexpr std::string_view sFragment = "line.frag.spv";
constexpr std::array<std::string_view, 3> sModules{ sLineVertex, sTriangleVertex, sFragment };

/// The corners of the two triangles a line is drawn as.
constexpr std::uint32_t sLineCorners = 6;

/// The trace's surface channel, whose distance every fragment reads.
constexpr std::array<VkDescriptorSetLayoutBinding, 1> sBindings{
    VkDescriptorSetLayoutBinding{
        Shaders::LINE_BIND_SURFACE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr },
};

/// A triangle's corner is a vertex, and a line's two ends are an instance.
constexpr std::array<VkVertexInputBindingDescription, 1> sTriangleBindings{
    VkVertexInputBindingDescription{ 0, sizeof(Rtx::DebugVertex), VK_VERTEX_INPUT_RATE_VERTEX },
};
constexpr std::array<VkVertexInputBindingDescription, 1> sLineBindings{
    VkVertexInputBindingDescription{ 0, 2 * sizeof(Rtx::DebugVertex), VK_VERTEX_INPUT_RATE_INSTANCE },
};

/// Where a `DebugVertex` that is the `end`th of a binding's is read from.
constexpr std::array<VkVertexInputAttributeDescription, Shaders::LINE_ATTRIBUTES> attributesOf(
    const std::uint32_t end
) {
    const std::uint32_t location = end * Shaders::LINE_ATTRIBUTES;
    const std::uint32_t offset = end * static_cast<std::uint32_t>(sizeof(Rtx::DebugVertex));
    return {
        VkVertexInputAttributeDescription{ location + Shaders::LINE_ATTRIBUTE_POSITION, 0, VK_FORMAT_R32G32B32_SFLOAT,
            offset + static_cast<std::uint32_t>(offsetof(Rtx::DebugVertex, mPosition)) },
        VkVertexInputAttributeDescription{ location + Shaders::LINE_ATTRIBUTE_COLOUR, 0, VK_FORMAT_R32G32B32A32_SFLOAT,
            offset + static_cast<std::uint32_t>(offsetof(Rtx::DebugVertex, mColour)) },
        VkVertexInputAttributeDescription{ location + Shaders::LINE_ATTRIBUTE_HIDDEN, 0, VK_FORMAT_R32_SFLOAT,
            offset + static_cast<std::uint32_t>(offsetof(Rtx::DebugVertex, mHidden)) },
    };
}

constexpr auto sTriangleAttributes = attributesOf(0);
constexpr auto sLineAttributes = [] {
    std::array<VkVertexInputAttributeDescription, std::size_t{ 2 } * Shaders::LINE_ATTRIBUTES> both{};
    std::ranges::copy(attributesOf(0), both.begin());
    std::ranges::copy(attributesOf(1), both.begin() + Shaders::LINE_ATTRIBUTES);
    return both;
}();

GraphicsPipelineSpec describeLines(const PipelineLayout& layout, VkFormat target) {
    return GraphicsPipelineSpec{
        .mLayout = layout,
        .mVertexBindings = sLineBindings,
        .mVertexAttributes = sLineAttributes,
        .mColourFormat = target,
        .mBlend = Blend::Over,
        .mVertexModule = sLineVertex,
        .mFragmentModule = sFragment,
        .mName = "debug lines",
    };
}

GraphicsPipelineSpec describeTriangles(const PipelineLayout& layout, VkFormat target) {
    return GraphicsPipelineSpec{
        .mLayout = layout,
        .mVertexBindings = sTriangleBindings,
        .mVertexAttributes = sTriangleAttributes,
        .mColourFormat = target,
        .mBlend = Blend::Over,
        .mVertexModule = sTriangleVertex,
        .mFragmentModule = sFragment,
        .mName = "debug triangles",
    };
}
} // namespace

LinePass::LinePass(const Device& device, const VkFormat target)
    : LinePass(device, target, ShaderCode(device, sModules)) {}

LinePass::LinePass(const Device& device, const VkFormat target, ShaderCode&& code)
    : mTarget(target)
    , mLayout(graphicsLayout<Shaders::LineConstants>(device, sBindings))
    , mLines(device, code, describeLines(mLayout, target))
    , mTriangles(device, code, describeTriangles(mLayout, target)) {}

void LinePass::record(const VkCommandBuffer commands, const Lines& what, GpuTimer* timer) const {
    const Image& target = what.mTarget;
    const Image& surface = what.mSurface;
    const Shaders::LineConstants& constants = what.mConstants;

    assert(
        constants.mExtent.x == target.getWidth() && constants.mExtent.y == target.getHeight()
        && "lines on a grid other than the target's"
    );
    assert(
        channelWidth(Rtx::Channel::Surface, constants.mTraced.x) == surface.getWidth()
        && constants.mTraced.y == surface.getHeight() && "a traced extent other than the surface channel's"
    );

    assert(!what.mDraws.empty());

    const GpuZone timed(timer, commands, Rtx::FrameZone::Lines);

    // Both vertex stages write Vulkan's own clip space, `+Y` down as the picture is indexed.
    beginDrawingOver(commands, target, ClipUp::Down, Underneath::Kept);

    // Each pipeline is handed the set and the block again: a push is only defined against
    // the layout in force, and the two layouts are the same in everything but the handle.
    const auto use = [&](const GraphicsPipeline<Shaders::LineConstants>& pipeline) {
        DescriptorWrites traced(pipeline);
        traced.image(Shaders::LINE_BIND_SURFACE, surface.describeStorage());

        bind(commands, pipeline);
        pushDescriptors(commands, pipeline, traced);
    };
    const auto take = [&](const GraphicsPipeline<Shaders::LineConstants>& pipeline, const DebugDraw& draw) {
        const VkBuffer bound = draw.mVertices->getHandle();
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &bound, &offset);
        draw.mVertices->nameForNext();

        Shaders::LineConstants about = constants;
        about.mOrigin -= draw.mAt;
        pipeline.push(commands, about);
    };

    // Every face first, so a mesh's lines lie over its fill and its neighbour's.
    use(mTriangles);
    for (const DebugDraw& draw : what.mDraws) {
        if (draw.mTriangleCount != 0) {
            take(mTriangles, draw);
            vkCmdDraw(commands, draw.mTriangleCount, 1, draw.mLineCount, 0);
        }
    }

    use(mLines);
    for (const DebugDraw& draw : what.mDraws) {
        if (draw.mLineCount != 0) {
            take(mLines, draw);
            vkCmdDraw(commands, sLineCorners, draw.mLineCount / 2, 0, 0);
        }
    }

    vkCmdEndRendering(commands);
}
} // namespace RtxVulkan
