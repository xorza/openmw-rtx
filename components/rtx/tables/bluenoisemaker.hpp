#pragma once

#include <cstdint>
#include <vector>

namespace Rtx
{
/// Independent void-and-cluster masks in the order read by the trace and display.
std::vector<std::uint32_t> makeBlueNoise();
} // namespace Rtx
