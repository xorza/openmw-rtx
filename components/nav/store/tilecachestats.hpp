#pragma once

#include <cstddef>

#include <components/resource/cachestats.hpp>

namespace Nav {
struct TileCacheStats {
    Resource::CacheStats mPacks;

    /// Tiles asked for, those that needed no build, and those play built and kept.
    std::size_t mAsked = 0;
    std::size_t mFound = 0;
    std::size_t mBuilt = 0;
};
} // namespace Nav
