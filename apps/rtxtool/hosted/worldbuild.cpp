#include "worldbuild.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <variant>
#include <vector>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwworld/navmeshplaces.hpp>
#include <apps/openmw/mwworld/navmeshpreparation.hpp>
#include <apps/rtxtool/instruments/digest.hpp>
#include <components/contentstore/key.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/misc/digestwords.hpp>
#include <components/misc/hashstate.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/types/areatype.hpp>
#include <components/platform/process.hpp>

#include "navplaces.hpp"

namespace RtxTool {
namespace {
template <class Kind>
constexpr std::size_t indexOf(const Kind kind) {
    return static_cast<std::size_t>(kind);
}

/// Reads every tile of `places` back out of `store`, once, into the figures of `build` that are the tiles' own.
void readBack(Nav::TileStore& store, const std::span<const Nav::StoredPlace> places, NavBuild& build) {
    std::set<ContentStore::Key> left;
    for (const Nav::StoredPlace& place : places) {
        left.insert(place.mTiles.begin(), place.mTiles.end());
    }

    std::map<ContentStore::Key, Misc::DigestWords> digests;
    std::array<std::vector<double>, indexOf(NavMeshKind::Count)> polygons;
    std::vector<Nav::StoredTile> found;
    while (!left.empty()) {
        const ContentStore::Key asked = *left.begin();
        if (store.read(asked, found) == nullptr) {
            // One that could not be built, which the preparation said.
            digests.emplace(asked, Misc::DigestWords{});
            left.erase(left.begin());
            continue;
        }
        // The rest of a place came with it.
        for (const Nav::StoredTile& tile : found) {
            if (left.erase(tile.mKey) == 0) {
                continue;
            }
            Misc::HashState bytes;
            bytes.add(tile.mMesh.getBytes());
            digests.emplace(tile.mKey, bytes.getWords());
            const std::span<const std::uint8_t> areas = tile.mMesh.view().mAreas;
            const bool hasWater = std::ranges::find(areas, Nav::AreaType_water) != areas.end();
            const bool hasGround = std::ranges::find(areas, Nav::AreaType_ground) != areas.end();
            polygons[indexOf(kindOfMesh(hasGround, hasWater))].push_back(static_cast<double>(areas.size()));
        }
    }

    // By key, as which thread was at a place first is chance.
    Misc::HashState digest;
    for (const auto& [key, bytes] : digests) {
        digest.add(key);
        digest.add(bytes);
    }
    build.mDigest = spellHash(digest.getWords());
    for (std::size_t kind = 0; kind < polygons.size(); ++kind) {
        build.mMeshes[kind] = NavSpread::of(polygons[kind]);
    }
}

std::optional<std::chrono::nanoseconds> readCpuTime() {
    const std::optional<Platform::Process::Usage> usage = Platform::Process::usage();
    return usage.has_value() ? std::optional(usage->mUser + usage->mSystem) : std::nullopt;
}
} // namespace

NavBuild buildWorld(const CellAddress& only, const std::uint32_t every, const std::filesystem::path& folder) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    std::vector<MWWorld::NavMeshPlace> places;
    const std::vector<MWWorld::NavMeshPlace> all = choosePlaces(only);
    for (std::size_t i = 0; i < all.size(); i += every) {
        places.push_back(all[i]);
    }

    std::filesystem::remove_all(folder);
    // It takes minutes with no frame.
    const Crash::HangPause waiting;
    NavBuild build;
    {
        Nav::TileStore store(folder);
        // Not the world's, which it reads its own cells by.
        ESM::ReadersCache readers;
        const std::optional<std::chrono::nanoseconds> cpuBefore = readCpuTime();
        const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
        MWWorld::NavMeshPreparation preparation(
            { .mStore = world.getStore(),
                .mReaders = readers,
                .mResources = *MWBase::Environment::get().getResourceSystem(),
                .mSettings = world.getNavigator()->getSettings().mRecast,
                .mTiles = store,
                .mPlaces = places }
        );
        while (!preparation.await(std::chrono::seconds(1)).isDone()) {
        }
        build.mSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - begun).count();
        if (const std::optional<std::chrono::nanoseconds> cpuAfter = readCpuTime(); cpuBefore && cpuAfter) {
            build.mCpuSeconds = std::chrono::duration<double>(*cpuAfter - *cpuBefore).count();
        }
        build.mThreads = preparation.countThreads();
        build.mStoredBytes = store.getStats().mWrittenBytes;

        std::array<std::vector<double>, indexOf(NavPlaceKind::Count)> took;
        for (std::size_t i = 0; i < places.size(); ++i) {
            const bool isRoom = std::holds_alternative<MWWorld::InteriorPlace>(places[i]);
            took[indexOf(isRoom ? NavPlaceKind::Room : NavPlaceKind::Outdoors)].push_back(
                std::chrono::duration<double, std::milli>(preparation.getTimes()[i]).count()
            );
        }
        for (std::size_t kind = 0; kind < took.size(); ++kind) {
            build.mPlaces[kind] = NavSpread::of(took[kind]);
        }

        // Which names no content, so no game takes the store for its own.
        preparation.finish(ContentStore::Key{});
        readBack(store, preparation.getBaked(), build);
    }
    std::filesystem::remove_all(folder);
    return build;
}
} // namespace RtxTool
