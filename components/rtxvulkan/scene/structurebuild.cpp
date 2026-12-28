#include "structurebuild.hpp"

#include <cassert>
#include <cstdint>

#include <osg/Vec3f>
#include <volk.h>

#include <components/rtx/scene/mesh.hpp>
#include <components/rtxvulkan/device/device.hpp>
#include <components/rtxvulkan/device/memory/barriers.hpp>
#include <components/rtxvulkan/device/memory/imageuse.hpp>

namespace Rtx
{
    VkAccelerationStructureGeometryKHR describeTriangles(
        const MeshRange& mesh, const VkDeviceAddress positions, const VkDeviceAddress indices)
    {
        return VkAccelerationStructureGeometryKHR{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
            .pNext = nullptr,
            .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
            .geometry = { .triangles = {
                              .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                              .pNext = nullptr,
                              .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                              .vertexData = { .deviceAddress = positions },
                              .vertexStride = sizeof(osg::Vec3f),
                              .maxVertex = mesh.mVertices.mCount > 0 ? mesh.mVertices.mCount - 1 : 0,
                              .indexType = VK_INDEX_TYPE_UINT32,
                              .indexData = { .deviceAddress = indices },
                              .transformData = {},
                          } },
            // **No duplicate candidate, or a see-through surface is counted twice.** The spec lets a
            // traversal report one triangle more than once unless the geometry says otherwise, and
            // `candidateStops` sums every report it gets.
            .flags = VK_GEOMETRY_OPAQUE_BIT_KHR | VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR,
        };
    }

    VkAccelerationStructureBuildGeometryInfoKHR describeBottomLevelBuild(
        const VkAccelerationStructureGeometryKHR& geometry, const StructureMotion motion)
    {
        // ALLOW_DATA_ACCESS is what lets a candidate's corners be fetched off the structure
        // (`GL_EXT_ray_tracing_position_fetch`), for the test that takes or passes it.
        constexpr VkBuildAccelerationStructureFlagsKHR every = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR
            | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_DATA_ACCESS_BIT_KHR;

        return VkAccelerationStructureBuildGeometryInfoKHR{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
            .pNext = nullptr,
            .type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
            // A mesh that deforms is refit, and an update has to be asked of the build that allows it. One that does
            // not may be asked what it would come to tight, for a fraction of a per cent against the half it gives
            // back; a refit writes back into the slack, so never both.
            .flags = every
                | (motion == StructureMotion::Refit ? VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR
                                                    : VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR),
            .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
            .srcAccelerationStructure = VK_NULL_HANDLE,
            .dstAccelerationStructure = VK_NULL_HANDLE,
            .geometryCount = 1,
            .pGeometries = &geometry,
            .ppGeometries = nullptr,
            .scratchData = {},
        };
    }

    StructureSizes sizesOf(
        const Device& device, const VkAccelerationStructureBuildGeometryInfoKHR& build, const std::uint32_t primitives)
    {
        assert(build.geometryCount == 1 && "a build of several geometries sized by one count");
        VkAccelerationStructureBuildSizesInfoKHR sizes{
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR,
            .pNext = nullptr,
            .accelerationStructureSize = 0,
            .updateScratchSize = 0,
            .buildScratchSize = 0,
        };
        vkGetAccelerationStructureBuildSizesKHR(device.getLogical().getHandle(),
            VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, &primitives, &sizes);
        return StructureSizes{ .mStructure = sizes.accelerationStructureSize,
            .mBuildScratch = sizes.buildScratchSize,
            .mUpdateScratch = sizes.updateScratchSize };
    }

    void barrierAfterBuild(const VkCommandBuffer commands)
    {
        handOver(commands,
            BufferUse{ VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
                VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR },
            BufferUse{ VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT
                    | VK_PIPELINE_STAGE_2_RAY_TRACING_SHADER_BIT_KHR,
                VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR });
    }
}
