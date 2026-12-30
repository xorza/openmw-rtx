#pragma once

#include <components/debug/debuglog.hpp>
#include <components/nav/navigator/settings.hpp>

namespace MWWorld {
/// What the player's settings ask of the navigator. The share of a walker that is under water as it swims is left at
/// nought, as a game setting of the content says it.
Nav::Settings makeNavigatorSettings(Debug::Level maxLogLevel);
} // namespace MWWorld
