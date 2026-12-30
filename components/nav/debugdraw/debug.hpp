#pragma once

#include <iosfwd>
#include <string>

#include <DetourStatus.h>

#include <components/nav/scene/changetype.hpp>
#include <components/nav/tile/recastmesh.hpp>
#include <components/nav/tile/tilebounds.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/status.hpp>

class dtNavMesh;

namespace Nav {
struct Version;
struct TilesPositionsRange;
struct AreaCosts;
struct DetourSettings;

std::ostream& operator<<(std::ostream& stream, const TileBounds& value);

std::ostream& operator<<(std::ostream& stream, Status value);

std::ostream& operator<<(std::ostream& s, const Water& v);

std::ostream& operator<<(std::ostream& s, const CellWater& v);

std::ostream& operator<<(std::ostream& s, const FlatHeightfield& v);

std::ostream& operator<<(std::ostream& s, const Heightfield& v);

std::ostream& operator<<(std::ostream& s, CollisionShapeType v);

std::ostream& operator<<(std::ostream& s, const AgentBounds& v);

struct WriteDtStatus {
    dtStatus mStatus;
};

std::ostream& operator<<(std::ostream& stream, const WriteDtStatus& value);

std::ostream& operator<<(std::ostream& stream, const Flag value);

struct WriteFlags {
    Flags mValue;
};

std::ostream& operator<<(std::ostream& stream, const WriteFlags& value);

std::ostream& operator<<(std::ostream& stream, AreaType value);

std::ostream& operator<<(std::ostream& stream, ChangeType value);

std::ostream& operator<<(std::ostream& stream, const Version& value);

std::ostream& operator<<(std::ostream& stream, const TilesPositionsRange& value);

std::ostream& operator<<(std::ostream& stream, const AreaCosts& value);

std::ostream& operator<<(std::ostream& stream, const DetourSettings& value);

class RecastMesh;
struct RecastSettings;

void writeToFile(
    const RecastMesh& recastMesh,
    const std::string& pathPrefix,
    const std::string& revision,
    const RecastSettings& settings
);
void writeToFile(const dtNavMesh& navMesh, const std::string& pathPrefix, const std::string& revision);
} // namespace Nav
