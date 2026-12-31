#ifndef OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_HOSTTYPES_H
#define OPENMW_COMPONENTS_RTXVULKAN_SHADERS_SHARED_HOSTTYPES_H

#include <components/rtx/shaders/hosttypes.h>
#include <components/rtx/shaders/portable.h>

// The core's shared names inside the backend's own. GLSL has one namespace, so a header here cannot qualify a name of
// the core's: this is the one place that opens another namespace, and C++ code names `Rtx::Shaders` where it means it.
#ifdef RTX_HOST
namespace RtxVulkan::Shaders {
using namespace Rtx::Shaders;
}
#endif

#endif
