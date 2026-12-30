#pragma once

#include <memory>

#include "guardednavmeshcacheitem.hpp"

namespace Nav {
using SharedNavMeshCacheItem = std::shared_ptr<GuardedNavMeshCacheItem>;
}
