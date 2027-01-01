#include "worldmap.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include <glm/vec2.hpp>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/store.hpp>
#include <components/cellreferences/cellreferences.hpp>
#include <components/cellreferences/placedreference.hpp>
#include <components/common/text/lower.hpp>
#include <components/convert/convert.hpp>
#include <components/debug/debuglog.hpp>
#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/esmreader.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/measures/worldposition.hpp>

namespace RtxTool {
namespace {
/// How far over the feet `coc` puts a player at the first-person eye stands: the lift the camera driver's
/// first correction measured at the pier (`CameraDriver::settleBody`).
constexpr float sEyeOverFeet = 162.0f;

/// The highest the ground of `land` stands, its heights read through `readers` into `data`, or nothing
/// where the record holds no heights.
std::optional<float> highestOf(
    Disk::FileSystem& disk,
    const ESM::Land& land,
    ESM::ReadersCache& readers,
    ESM::Land::LandData& data
) {
    if ((land.mDataTypes & ESM::Land::DATA_VHGT) == 0) {
        return std::nullopt;
    }

    // A record the game made rather than read keeps its data, which nothing reads a file for.
    if (land.mContext.filename.empty()) {
        const ESM::Land::LandData* held = land.getLandData();
        if (held == nullptr || (held->mDataLoaded & ESM::Land::DATA_VHGT) == 0) {
            return std::nullopt;
        }
        return held->mMaxHeight;
    }

    data.mDataLoaded = 0;
    const ESM::ReadersCache::BusyItem reader = readers.get(static_cast<std::size_t>(land.mContext.index));
    reader->openAt(disk, land.mContext);
    ESM::loadLandRecordData(ESM::Land::DATA_VHGT, *reader, data);
    return data.mMaxHeight;
}

/// Notes the interior each door that stands in `cell` leads into, lower case.
void noteEntered(
    const ESM::CellReferences& references,
    const ESM::Cell& cell,
    std::unordered_set<std::string>& entered
) {
    for (const ESM::PlacedReference& placed : references.of(cell.mId)) {
        const ESM::ReferenceExtras& extras = references.extrasOf(placed);
        if (!extras.mIsDeleted && extras.mTeleport && !extras.mDestCell.empty()) {
            entered.insert(Common::lowerCase(extras.mDestCell));
        }
    }
}
} // namespace

WorldMap readWorldMap(Disk::FileSystem& disk) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    const MWWorld::ESMStore& store = world.getStore();

    WorldMap map;
    map.mFiles = world.getContentFiles();

    ESM::ReadersCache readers(disk);
    ESM::Land::LandData data;
    for (const ESM::Land& land : store.get<ESM::Land>()) {
        if (const std::optional<float> highest = highestOf(disk, land, readers, data)) {
            map.mLand.push_back(LandCell{ .mCell = glm::ivec2(land.mX, land.mY), .mHighest = *highest });
        }
    }

    // **Only a room a door leads into**, from outside or from another room: a player walks into no other, and a
    // content's test cells, which nothing leads to, have no lamps to light them by design.
    const ESM::CellReferences& references = store.getReferences();
    std::unordered_set<std::string> entered;
    const MWWorld::Store<ESM::Cell>& cells = store.get<ESM::Cell>();
    for (auto cell = cells.extBegin(); cell != cells.extEnd(); ++cell) {
        noteEntered(references, *cell, entered);
    }
    // Every room walked before any is kept, since a door into one may stand in a room read after it.
    std::vector<Room> rooms;
    for (auto cell = cells.intBegin(); cell != cells.intEnd(); ++cell) {
        noteEntered(references, *cell, entered);

        Room room{ .mName = cell->mName, .mFile = std::numeric_limits<std::uint32_t>::max(), .mReferences = 0 };
        for (const ESM::PlacedReference& placed : references.of(cell->mId)) {
            // A file that adds to another's room keeps the numbers of what that one put there.
            room.mFile = std::min(room.mFile, static_cast<std::uint32_t>(placed.mNumber.mContentFile));
            room.mReferences += references.extrasOf(placed).mIsDeleted ? 0 : 1;
        }
        if (room.mReferences > 0) {
            rooms.push_back(std::move(room));
        }
    }
    for (Room& room : rooms) {
        if (entered.contains(Common::lowerCase(room.mName))) {
            map.mRooms.push_back(std::move(room));
        } else {
            ++map.mRoomsNoDoorEnters;
        }
    }

    map.mEyeIn = [](const std::string_view room) -> std::optional<Measures::WorldPosition> {
        // A room `coc` cannot stand a player in is no room a tour can show.
        ESM::Position where{};
        if (MWBase::Environment::get().getWorld()->findInteriorPosition(room, where).empty()) {
            Log(Debug::Warning) << "Tour: no place to stand in \"" << room << "\", left out";
            return std::nullopt;
        }
        return Measures::WorldPosition(Convert::toGlm(where.asVec3())) + glm::dvec3(0.0, 0.0, double{ sEyeOverFeet });
    };
    return map;
}
} // namespace RtxTool
