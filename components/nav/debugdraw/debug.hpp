#pragma once

#include <iosfwd>

#include <components/nav/tile/tilebounds.hpp>
#include <components/nav/types/agentbounds.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/status.hpp>

namespace Nav {
struct TileRange;
struct AreaCosts;
struct DetourSettings;

std::ostream& operator<<(std::ostream& stream, const TileBounds& value);

std::ostream& operator<<(std::ostream& stream, Status value);

std::ostream& operator<<(std::ostream& s, CollisionShapeType v);

std::ostream& operator<<(std::ostream& s, const AgentBounds& v);

std::ostream& operator<<(std::ostream& stream, const Flag value);

struct WriteFlags {
    Flags mValue;
};

std::ostream& operator<<(std::ostream& stream, const WriteFlags& value);

std::ostream& operator<<(std::ostream& stream, AreaType value);

std::ostream& operator<<(std::ostream& stream, const TileRange& value);

std::ostream& operator<<(std::ostream& stream, const AreaCosts& value);

std::ostream& operator<<(std::ostream& stream, const DetourSettings& value);
} // namespace Nav
