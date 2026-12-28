#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include <vulkan/vulkan_core.h>

namespace Rtx
{
    class Device;
    struct MeshRange;

    /// One mesh's triangles as the builder takes them, out of addresses a caller worked out.
    /// `maxVertex` is guarded, because a freed slot holds a count of zero and subtracting one
    /// there hands the driver four billion vertices. Opaque as built and overridden per instance,
    /// because opacity is the material's and a mesh does not carry one.
    VkAccelerationStructureGeometryKHR describeTriangles(
        const MeshRange& mesh, VkDeviceAddress positions, VkDeviceAddress indices);

    /// Whether a bottom level is built once or refit as its mesh deforms, which its build flags say.
    enum class StructureMotion : std::uint8_t
    {
        Still,
        Refit,
    };

    /// A bottom level built from nothing over `geometry`, which outlives what is returned: what its sizes are asked
    /// with, and its build recorded with once the structure and its scratch are named in it. A refit or a rebuild
    /// starts from it too, since an update is asked of the flags of the build that allowed one.
    VkAccelerationStructureBuildGeometryInfoKHR describeBottomLevelBuild(
        const VkAccelerationStructureGeometryKHR& geometry, StructureMotion motion);

    /// What the driver says a structure takes, in bytes.
    struct StructureSizes
    {
        VkDeviceSize mStructure = 0;
        VkDeviceSize mBuildScratch = 0;
        VkDeviceSize mUpdateScratch = 0;
    };

    /// What `build`, of one geometry of `primitives`, takes on `device`.
    StructureSizes sizesOf(
        const Device& device, const VkAccelerationStructureBuildGeometryInfoKHR& build, std::uint32_t primitives);

    /// Everything between a build and whatever reads the structure it wrote.
    void barrierAfterBuild(VkCommandBuffer commands);

    /// The scratch one run of structure builds is described in. Members and not locals, because a
    /// build info holds `pGeometries` by pointer and a cell arriving must not allocate four vectors.
    /// Every geometry is placed by `sizeTo` before any build info names one, because a vector
    /// grown while a pointer points into it moves its storage.
    struct StructureBuildBatch
    {
        std::vector<VkAccelerationStructureGeometryKHR> mGeometries;

        std::vector<VkAccelerationStructureBuildGeometryInfoKHR> mBuilds;
        std::vector<VkAccelerationStructureBuildRangeInfoKHR> mRanges;
        std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> mRangePointers;

        /// Room for `count` descriptions, each one cleared because a filler may skip a mesh with
        /// no triangles, and an empty list of range pointers, because how many there are is what
        /// the filler decides.
        void sizeTo(std::size_t count)
        {
            mGeometries.assign(count, VkAccelerationStructureGeometryKHR{});
            mBuilds.assign(count, VkAccelerationStructureBuildGeometryInfoKHR{});
            mRanges.assign(count, VkAccelerationStructureBuildRangeInfoKHR{});

            mRangePointers.clear();
            mRangePointers.reserve(count);
        }
    };
}
