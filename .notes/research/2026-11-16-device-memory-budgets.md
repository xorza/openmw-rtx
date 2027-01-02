# What a device's memory budget is — 2026-11-16

What each API, driver and engine states of the memory a process may take of a device, read for the content
arena's cap.

- **Vulkan.** `VkPhysicalDeviceMemoryBudgetPropertiesEXT::heapBudget` is "a guideline for how much total memory the
  current process can use at any given time", which "may change based on other activity in the system";
  `heapUsage` is "an estimate of how much memory the current process has allocated from that heap"
  ([reference](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceMemoryBudgetPropertiesEXT.html)).
- **RADV** computes `heap_budget = heap_size - global_heap_usage + app_heap_usage`: what is free plus what the process
  holds, with no margin
  ([patch](https://lists.freedesktop.org/archives/mesa-dev/2019-June/220081.html),
  [heap fix](https://lists.freedesktop.org/archives/mesa-commit/2021-May/118852.html)). NVIDIA's Linux formula is not
  published.
- **Windows.** The budget is the OS's and "can fluctuate noticeably as background processes wake-up and sleep; and
  fluctuate dramatically when the user switches away"; a process over it "will be intermittently frozen … and/or the
  creation APIs will return failure"; even simple applications should "destroy unused API objects roughly once a frame"
  ([D3D12 residency](https://learn.microsoft.com/en-us/windows/win32/direct3d12/residency),
  [DXGI_QUERY_VIDEO_MEMORY_INFO](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/ns-dxgi1_4-dxgi_query_video_memory_info)).
- **VMA** reads the budget inside `vmaSetCurrentFrameIndex`, to be called every frame; without the extension it assumes
  80% of each heap; `VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT` is for non-essential resources ([staying within
  budget](https://gpuopen-librariesandsdks.github.io/VulkanMemoryAllocator/html/staying_within_budget.html)).
- **Dawn** caps its budget at 95% of the OS's, less an external reservation, and evicts least recently used heaps only
  when making one resident would pass it
  ([ResidencyManagerD3D12](https://dawn.googlesource.com/dawn/+/f56f19059b12dd5dd358937b5af3d6394762c45e/src/dawn_native/d3d12/ResidencyManagerD3D12.cpp)).
- **Unreal** sizes its texture streaming pool as a percentage of video memory (`r.Streaming.PoolSizeVRAMPercentage`, 70
  by default) with a clamp, or as a fixed size
  ([configuration](https://dev.epicgames.com/documentation/unreal-engine/texture-streaming-configuration-in-unreal-engine)).
- **Metal** offers `recommendedMaxWorkingSetSize` and purgeable state: a volatile resource may be discarded by the
  system under pressure ([MTLPurgeableState](https://developer.apple.com/documentation/metal/mtlpurgeablestate.md)).
- **Priorities on Vulkan.** `VK_EXT_pageable_device_local_memory` lets `vkSetDeviceMemoryPriorityEXT` change an
  allocation's priority after it is made, so the driver demotes low priority first
  ([reference](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_pageable_device_local_memory.html));
  RADV does not implement it ([Mesa issue 9224](https://gitlab.freedesktop.org/mesa/mesa/-/issues/9224)).
