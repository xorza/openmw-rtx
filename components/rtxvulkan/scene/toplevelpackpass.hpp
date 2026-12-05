#pragma once

#include <cstddef>
#include <cstdint>

#include <osg/Vec2i>
#include <vulkan/vulkan_core.h>

#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtxvulkan/pipeline/computepipeline.hpp>
#include <components/rtxvulkan/shaders/shared/toplevelpack.h>

namespace Rtx
{
    class Device;

    /// Packs a top level's rows for its build: the rows that place an instance, in slot order, and
    /// none of the rows between them, each carried to the frame's origin (`toplevelpack.comp`). One
    /// pipeline, which every scene records ahead of each build of its top level.
    class TopLevelPackPass
    {
    public:
        explicit TopLevelPackPass(const Device& device);

        /// A row by slot: what a build reads of an instance, its transform about the corner `mTile` names
        /// (`InstanceRecord::mAbout`, `SceneOrigin::getTile`) and not about the frame's.
        struct Row
        {
            VkAccelerationStructureInstanceKHR mInstance{};
            osg::Vec2i mTile;

            /// The rest of the row's last word, named and nought: a row is compared and copied by its bytes.
            std::uint64_t mUnused = 0;
        };

        /// What one packing reads and writes: the rows by slot, where they go, each block's first
        /// place, how many rows there are by slot, and the origin the packed rows are laid about.
        struct Packing
        {
            VkDeviceAddress mRows = 0;
            VkDeviceAddress mPacked = 0;
            VkDeviceAddress mStarts = 0;
            std::uint32_t mCount = 0;
            SceneOrigin mAbout;
        };

        /// Records the packing and orders its writes against the build that reads them. The rows
        /// and the starts were written by the host ahead of the submit.
        void record(VkCommandBuffer commands, const Packing& what) const;

    private:
        PipelineLayout mLayout;
        ComputePipeline<Shaders::TopLevelPackConstants> mPipeline;
    };

    /// A word of the rows the packing moves, a `uvec4` (`Shaders::TOP_LEVEL_ROW_WORDS`).
    inline constexpr std::size_t sTopLevelWordBytes = 16;

    static_assert(sizeof(TopLevelPackPass::Row) == std::size_t{ Shaders::TOP_LEVEL_SLOT_WORDS } * sTopLevelWordBytes,
        "a row by slot is the words the packing reads");
    static_assert(
        sizeof(VkAccelerationStructureInstanceKHR) == std::size_t{ Shaders::TOP_LEVEL_ROW_WORDS } * sTopLevelWordBytes,
        "a row a build reads is the words the packing writes");
    static_assert(
        offsetof(TopLevelPackPass::Row, mTile) == std::size_t{ Shaders::TOP_LEVEL_ABOUT_WORD } * sTopLevelWordBytes,
        "a row's corner where the packing reads it");
}
