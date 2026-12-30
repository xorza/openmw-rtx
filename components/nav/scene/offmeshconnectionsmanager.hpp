#pragma once

#include <map>
#include <set>
#include <unordered_set>
#include <vector>

#include <components/misc/guarded.hpp>
#include <components/nav/navigator/settings.hpp>
#include <components/nav/tile/offmeshconnection.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/objectid.hpp>

namespace Nav {
class OffMeshConnectionsManager {
public:
    explicit OffMeshConnectionsManager(const RecastSettings& settings);

    void add(const ObjectId id, const OffMeshConnection& value);

    std::set<TilePosition> remove(const ObjectId id);

    std::vector<OffMeshConnection> get(const TilePosition& tilePosition) const;

private:
    struct Values {
        std::multimap<ObjectId, OffMeshConnection> mById;
        std::map<TilePosition, std::unordered_set<ObjectId>> mByTilePosition;
    };

    const RecastSettings& mSettings;
    Misc::ScopeGuarded<Values> mValues;
};
} // namespace Nav
