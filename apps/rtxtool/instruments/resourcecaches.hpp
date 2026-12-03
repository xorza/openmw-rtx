#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <components/resource/cachestats.hpp>

namespace DetourNavigator
{
    struct AsyncNavMeshUpdaterStats;
}

namespace Resource
{
    class ResourceSystem;
}

namespace RtxTool
{
    /// One of the game's resource caches as its stats name it (`Resource::reportStats`'s prefix) and what it counted.
    struct NamedCacheStats
    {
        std::string mName;
        Resource::CacheStats mStats;
    };

    /// Every cache `resources` reports that has loaded anything, in the order its stats list them: read through
    /// `Resource::ResourceSystem::reportStats`, the profiler's own route, so a cache it reports is one this reads.
    std::vector<NamedCacheStats> readResourceCaches(const Resource::ResourceSystem& resources);

    /// The caches as one line, each `<name> loaded <n> (<r> again) of <g> asks, <c> waited on a load in flight, holds
    /// <b> MiB`: what a run's loaders read, how much of it a cache that kept more would have saved, and what each
    /// keeps now.
    std::string describeResourceCaches(std::span<const NamedCacheStats> caches);

    /// The navigator's tile cache as the same line's part, `the navigator's tiles <f> found of <g> asks, <r> read from
    /// their store and <w> handed to it, holds <b> MiB in <u> used and <k> kept`: a cache under the same budget that
    /// the resource system's stats leave out, with what the store did for the asks it did not answer: the tiles it
    /// answered, and those Recast made that it was handed to write. A tile made again for a change to a standing one
    /// is in neither, and nor is one that came to no mesh.
    std::string describeNavigatorTiles(const DetourNavigator::AsyncNavMeshUpdaterStats& updater);
}
