#pragma once

#include <string>
#include <vector>

namespace Launcher
{
std::vector<std::string> enumerateOpenALDevices();
std::vector<std::string> enumerateOpenALDevicesHrtf();
} // namespace Launcher
