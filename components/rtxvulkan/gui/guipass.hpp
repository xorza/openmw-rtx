#pragma once

#include <cstdint>
#include <span>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/pipeline/graphicspipeline.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>

namespace Rtx
{
    class Buffer;
    class Device;
    class Image;
    class ShaderCode;

    /// One run of vertices drawn with one texture. A run and not an index range, because MyGUI
    /// hands over triangle lists and no indices: a batch is a stretch of the vertex buffer and a
    /// texture to read while drawing it.
    struct GuiDraw
    {
        VkImageView mTexture = VK_NULL_HANDLE;
        std::uint32_t mFirstVertex = 0;
        std::uint32_t mVertexCount = 0;

        /// Which of the pass's pipelines draws it: how it reaches what is there, and what its
        /// texture holds. Runs are recorded in the order given and the pipeline is bound again only
        /// where it changes, so a caller that keeps like with like pays for one bind.
        Blend mBlend = Blend::Over;
        AlphaForm mSource = AlphaForm::Straight;

        /// The layout the texture is read in: an interface texture's, or `GENERAL` for the picture
        /// under the interface, which a read back copies from that layout.
        VkImageLayout mLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    };

    /// The GUI, over the finished picture — after tone mapping, because MyGUI picked its colours
    /// looking at a monitor and a curve meant for radiance turns a menu grey. The only triangles
    /// in this backend, because a font atlas is not something to trace.
    class GuiPass
    {
    public:
        /// @param target what is drawn into is made in, `PresentTarget::formatOf` its range.
        GuiPass(const Device& device, VkFormat target);

        VkFormat getTargetFormat() const { return mTarget; }

        /// @param target what to draw, in `VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL` and made with
        ///        `VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT`, which is asserted. Not loaded: the first
        ///        draw is the picture, `Blend::None` over the whole of it.
        /// @param vertices every batch's vertices in one buffer, in `Rtx::GuiVertex` layout.
        /// @param draws what to draw and what to read while drawing it, in order, the picture
        ///        first. Each texture must be in the layout its draw names.
        void record(VkCommandBuffer commands, const Image& target, const Buffer& vertices,
            std::span<const GuiDraw> draws) const;

    private:
        /// The pipelines made of one read of their two files, which `code` holds until they are.
        GuiPass(const Device& device, VkFormat target, ShaderCode&& code);

        const GraphicsPipeline<NoConstants>& pipelineFor(const GuiDraw& draw) const;

        VkFormat mTarget;

        /// Five, because a blend mode is baked into a pipeline: over or added, of a straight texture
        /// or a premultiplied one, and the picture under all of them, which replaces. The
        /// alternative is `VK_EXT_extended_dynamic_state3`, which is a device feature to require and
        /// a driver path to trust for something that is five objects compiled once at startup. One
        /// layout between them, which differ in nothing a layout states.
        PipelineLayout mLayout;
        GraphicsPipeline<NoConstants> mReplace;
        GraphicsPipeline<NoConstants> mOver;
        GraphicsPipeline<NoConstants> mAdditive;
        GraphicsPipeline<NoConstants> mOverPremultiplied;
        GraphicsPipeline<NoConstants> mAdditivePremultiplied;

        /// Clamped, because a widget's atlas entry runs to the edge of what it was given and
        /// wrapping would fetch the glyph next to it.
        Sampler mSampler;
    };
}
