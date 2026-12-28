#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include <vulkan/vulkan_core.h>

#include <components/rtxvulkan/device/lifetime/handles.hpp>
#include <components/rtxvulkan/pipeline/graphicspipeline.hpp>
#include <components/rtxvulkan/pipeline/pipeline.hpp>
#include <components/rtxvulkan/present/presenttarget.hpp>

namespace Rtx
{
    class Buffer;
    class Device;
    class Image;
    class ShaderCode;

    struct GuiDraw
    {
        VkImageView mTexture = VK_NULL_HANDLE;
        std::uint32_t mFirstVertex = 0;
        std::uint32_t mVertexCount = 0;
        Blend mBlend = Blend::Over;
        AlphaForm mSource = AlphaForm::Straight;
        VkImageLayout mLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    };

    class GuiPass
    {
    public:
        explicit GuiPass(const Device& device);

        void record(VkCommandBuffer commands, const Image& target, const Buffer& vertices,
            std::span<const GuiDraw> draws, bool isHdr, float paperWhiteNits = 203.0f) const;

    private:
        struct PipelineSet
        {
            PipelineSet(
                const Device& device, ShaderCode& code, const PipelineLayout& layout, bool isHdr, float paperWhiteNits);

            GraphicsPipeline<NoConstants> mPicture;
            GraphicsPipeline<NoConstants> mReplace;
            GraphicsPipeline<NoConstants> mOver;
            GraphicsPipeline<NoConstants> mAdditive;
            GraphicsPipeline<NoConstants> mOverPremultiplied;
            GraphicsPipeline<NoConstants> mAdditivePremultiplied;
        };

        const GraphicsPipeline<NoConstants>& pipelineFor(const GuiDraw& draw, bool isPicture, bool isHdr) const;

        const Device& mDevice;
        PipelineLayout mLayout;
        PipelineSet mSdr;
        mutable float mHdrPaperWhiteNits = 203.0f;
        mutable std::optional<PipelineSet> mHdr;
        Sampler mSampler;
    };
}
