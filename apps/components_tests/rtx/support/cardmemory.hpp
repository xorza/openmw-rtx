#pragma once

#include <vulkan/vulkan_core.h>

namespace Rtx::Testing {
/// An RTX 2060's memory as the Vulkan Hardware Database reports it: report 46422, driver
/// 590.48.01 on Linux. Three heaps — six gigabytes of video memory, twenty-five of system memory,
/// and a 246 MiB window the host writes into, listed last.
inline VkPhysicalDeviceMemoryProperties turingMemory() {
    VkPhysicalDeviceMemoryProperties memory{};
    memory.memoryHeapCount = 3;
    memory.memoryHeaps[0] = VkMemoryHeap{ .size = 6442450944ull, .flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT };
    memory.memoryHeaps[1] = VkMemoryHeap{ .size = 25177847808ull, .flags = 0 };
    memory.memoryHeaps[2] = VkMemoryHeap{ .size = 257949696ull, .flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT };

    memory.memoryTypeCount = 5;
    memory.memoryTypes[0] = VkMemoryType{ .propertyFlags = 0, .heapIndex = 1 };
    memory.memoryTypes[1] = VkMemoryType{ .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, .heapIndex = 0 };
    memory.memoryTypes[2]
        = VkMemoryType{ .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              .heapIndex = 1 };
    memory.memoryTypes[3] = VkMemoryType{ .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
            | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
        .heapIndex = 1 };
    memory.memoryTypes[4] = VkMemoryType{ .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
            | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        .heapIndex = 2 };
    return memory;
}

/// A high-end NVIDIA laptop GPU, as `vulkaninfo` reports it under resizable BAR: one heap of
/// video memory, host-visible throughout.
inline VkPhysicalDeviceMemoryProperties adaMemory() {
    VkPhysicalDeviceMemoryProperties memory{};
    memory.memoryHeapCount = 2;
    memory.memoryHeaps[0] = VkMemoryHeap{ .size = 17171480576ull, .flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT };
    memory.memoryHeaps[1] = VkMemoryHeap{ .size = 50259394560ull, .flags = 0 };

    memory.memoryTypeCount = 5;
    memory.memoryTypes[0] = VkMemoryType{ .propertyFlags = 0, .heapIndex = 1 };
    memory.memoryTypes[1] = VkMemoryType{ .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, .heapIndex = 0 };
    memory.memoryTypes[2]
        = VkMemoryType{ .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
              .heapIndex = 1 };
    memory.memoryTypes[3] = VkMemoryType{ .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
            | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
        .heapIndex = 1 };
    memory.memoryTypes[4] = VkMemoryType{ .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT
            | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
        .heapIndex = 0 };
    return memory;
}

/// An RX 6800 under RADV, as `vulkaninfo` reports it on Mesa's drm-shim for `NAVI21`: the
/// 256 MiB window last among the heaps, a second type of each kind that only buffers take (RADV's
/// 32-bit ones), and AMD's device-coherent types after them, which no request may be placed in.
inline VkPhysicalDeviceMemoryProperties rdna2Memory() {
    constexpr VkMemoryPropertyFlags local = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
    constexpr VkMemoryPropertyFlags visible
        = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    constexpr VkMemoryPropertyFlags cached = visible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    constexpr VkMemoryPropertyFlags coherent
        = VK_MEMORY_PROPERTY_DEVICE_COHERENT_BIT_AMD | VK_MEMORY_PROPERTY_DEVICE_UNCACHED_BIT_AMD;

    VkPhysicalDeviceMemoryProperties memory{};
    memory.memoryHeapCount = 3;
    memory.memoryHeaps[0] = VkMemoryHeap{ .size = 16911433728ull, .flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT };
    memory.memoryHeaps[1] = VkMemoryHeap{ .size = 16746784768ull, .flags = 0 };
    memory.memoryHeaps[2] = VkMemoryHeap{ .size = 268435456ull, .flags = VK_MEMORY_HEAP_DEVICE_LOCAL_BIT };

    memory.memoryTypeCount = 11;
    memory.memoryTypes[0] = VkMemoryType{ .propertyFlags = local, .heapIndex = 0 };
    memory.memoryTypes[1] = VkMemoryType{ .propertyFlags = local, .heapIndex = 0 };
    memory.memoryTypes[2] = VkMemoryType{ .propertyFlags = visible, .heapIndex = 1 };
    memory.memoryTypes[3] = VkMemoryType{ .propertyFlags = local | visible, .heapIndex = 2 };
    memory.memoryTypes[4] = VkMemoryType{ .propertyFlags = local | visible, .heapIndex = 2 };
    memory.memoryTypes[5] = VkMemoryType{ .propertyFlags = cached, .heapIndex = 1 };
    memory.memoryTypes[6] = VkMemoryType{ .propertyFlags = cached, .heapIndex = 1 };
    memory.memoryTypes[7] = VkMemoryType{ .propertyFlags = local | coherent, .heapIndex = 0 };
    memory.memoryTypes[8] = VkMemoryType{ .propertyFlags = visible | coherent, .heapIndex = 1 };
    memory.memoryTypes[9] = VkMemoryType{ .propertyFlags = local | visible | coherent, .heapIndex = 2 };
    memory.memoryTypes[10] = VkMemoryType{ .propertyFlags = cached | coherent, .heapIndex = 1 };
    return memory;
}
} // namespace Rtx::Testing
