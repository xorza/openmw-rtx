#include "worldbuild.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <system_error>
#include <variant>
#include <vector>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwworld/navmeshplaces.hpp>
#include <apps/openmw/mwworld/navmeshpreparation.hpp>
#include <apps/rtxtool/model/navbuild.hpp>
#include <apps/rtxtool/model/place.hpp>
#include <components/common/hash/digestwords.hpp>
#include <components/common/hash/hashstate.hpp>
#include <components/common/language/result.hpp>
#include <components/common/time/clock.hpp>
#include <components/contentstore/key.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilepack.hpp>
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

/// Reads every tile of what `places` were baked to back out of `store`, once, into the figures of `build` that are the
/// tiles' own.
void readBack(
    Nav::TileStore& store,
    const std::span<const MWWorld::NavMeshPlace> places,
    const std::span<const Nav::StoredPlace> baked,
    NavBuild& build
) {
    assert(places.size() == baked.size());
    std::map<ContentStore::Key, DigestWords> digests;
    std::array<std::vector<double>, indexOf(NavMeshKind::Count)> polygons;
    build.mPlaceMeshes.reserve(places.size());
    for (std::size_t i = 0; i < places.size(); ++i) {
        const Nav::StoredPlace& place = baked[i];
        const Nav::TilePack pack = store.readPlace(place.mKey);
        for (const ContentStore::Key& tile : place.mTiles) {
            const auto [digest, isFirst] = digests.try_emplace(tile);
            const Nav::TileBlock* const mesh = pack.find(tile);
            // None for one that could not be built, which the preparation said.
            if (!isFirst || mesh == nullptr) {
                continue;
            }
            HashState bytes;
            bytes.add(mesh->getBytes());
            digest->second = bytes.getWords();
            const std::span<const std::uint8_t> areas = mesh->view().mAreas;
            const bool hasWater = std::ranges::find(areas, Nav::AreaType_water) != areas.end();
            const bool hasGround = std::ranges::find(areas, Nav::AreaType_ground) != areas.end();
            polygons[indexOf(kindOfMesh(hasGround, hasWater))].push_back(static_cast<double>(areas.size()));
        }

        PlaceMeshes& meshes = build.mPlaceMeshes.emplace_back(
            PlaceMeshes{ .mPlace = addressOf(places[i]).getSpelling(), .mMeshes = {} }
        );
        for (const ContentStore::Key& tile : place.mTiles) {
            meshes.mMeshes.push_back(digests.at(tile)[0]);
        }
        std::ranges::sort(meshes.mMeshes);
    }

    // By key, as which thread was at a place first is chance.
    HashState digest;
    for (const auto& [key, bytes] : digests) {
        digest.add(key);
        digest.add(bytes);
    }
    build.mDigest = Common::spellHash(digest.getWords());
    for (std::size_t kind = 0; kind < polygons.size(); ++kind) {
        build.mMeshes[kind] = NavSpread::of(polygons[kind]);
    }
}

std::optional<std::chrono::nanoseconds> readCpuTime() {
    const std::optional<Platform::Process::Usage> usage = Platform::Process::usage();
    return usage.has_value() ? std::optional(usage->mUser + usage->mSystem) : std::nullopt;
}

/// Removes the store in `folder`, as a build that found a tile there would not make it.
void removeStore(Disk::FileSystem& disk, const std::filesystem::path& folder) {
    if (const Result<void, std::error_code> removed = disk.removeTree(folder); !removed.isOk()) {
        throw std::runtime_error(
            "the tiles in " + Files::pathToUnicodeString(folder) + " could not be removed: " + removed.error().message()
        );
    }
}
} // namespace

NavBuild buildWorld(
    Threads::ThreadSystem& threads,
    Disk::FileSystem& disk,
    const CellAddress& only,
    const std::uint32_t every,
    const std::filesystem::path& folder
) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    std::vector<MWWorld::NavMeshPlace> places;
    const std::vector<MWWorld::NavMeshPlace> all = choosePlaces(only);
    for (std::size_t i = 0; i < all.size(); i += every) {
        places.push_back(all[i]);
    }

    removeStore(disk, folder);
    // It takes minutes with no frame.
    const Crash::HangPause waiting;
    NavBuild build;
    {
        Nav::TileStore store(threads, disk, folder);
        const std::optional<std::chrono::nanoseconds> cpuBefore = readCpuTime();
        const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
        MWWorld::NavMeshPreparation preparation(
            { .mThreads = threads,
                .mStore = world.getStore(),
                .mLands = world.getLandManager(),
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
                Common::millisecondsOf(preparation.getTimes()[i])
            );
        }
        for (std::size_t kind = 0; kind < took.size(); ++kind) {
            build.mPlaces[kind] = NavSpread::of(took[kind]);
        }

        // Which names no content, so no game takes the store for its own.
        preparation.finish(ContentStore::Key{});
        readBack(store, places, preparation.getBaked(), build);
    }
    removeStore(disk, folder);
    return build;
}
} // namespace RtxTool
