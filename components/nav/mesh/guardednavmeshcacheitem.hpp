#pragma once

namespace Misc {
template <class T>
class ScopeGuarded;
}

namespace Nav {
class NavMeshCacheItem;

using GuardedNavMeshCacheItem = Misc::ScopeGuarded<NavMeshCacheItem>;
} // namespace Nav
