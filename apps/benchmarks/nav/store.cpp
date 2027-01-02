#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <vector>

#include <benchmark/benchmark.h> // IWYU pragma: keep: the library's one public header

#include <apps/components_tests/nav/voxelscene.hpp>
#include <components/contentstore/key.hpp>
#include <components/disk/filesystem.hpp>
#include <components/nav/store/placeindex.hpp>
#include <components/nav/store/tilecache.hpp>
#include <components/nav/store/tilepack.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/resource/cachebudget.hpp>
#include <components/threads/threadsystem.hpp>

#include "benches.hpp"

namespace Nav::Benches {
namespace {
/// The tiles an outdoor place holds by the median, and the places a player has round them with some they left.
constexpr std::uint64_t sTiles = 90;
constexpr std::uint64_t sPlaces = 64;

ContentStore::Key makeKey(const std::uint64_t place, const std::uint64_t tile) {
    // Spread as a digest is, by an odd multiplier.
    return ContentStore::Key{ .mHash = { (place * sTiles + tile + 1) * 0x9e3779b97f4a7c15, place } };
}

/// A place's tiles, each a floor with a wall through it.
std::vector<StoredTile> makeTiles(const std::uint64_t place) {
    Tests::VoxelScene scene;
    scene.addFloor({ 0, 128 }, { 0, 128 }, 0);
    scene.addWall({ 20, 100 }, { 60, 64 }, { 0, 40 });
    const TileMesh mesh = Tests::build(scene);
    std::vector<StoredTile> tiles;
    tiles.reserve(sTiles);
    for (std::uint64_t tile = 0; tile < sTiles; ++tile) {
        tiles.push_back({ .mKey = makeKey(place, tile), .mMesh = mesh });
    }
    return tiles;
}

/// A store of `sPlaces` places in a folder of its own, which goes with it.
struct Stored {
    std::filesystem::path mFolder = std::filesystem::temp_directory_path()
        / std::format("openmw-nav-bench-{}", std::chrono::steady_clock::now().time_since_epoch().count());
    Threads::ThreadSystem mThreads{ 1 };
    Disk::FileSystem mDisk;
    std::unique_ptr<TileStore> mStore = std::make_unique<TileStore>(mThreads, mDisk, mFolder);
    PlaceIndex mPlaces;

    Stored() {
        std::vector<StoredPlace> places;
        for (std::uint64_t place = 0; place < sPlaces; ++place) {
            const std::vector<StoredTile> tiles = makeTiles(place);
            const ContentStore::Key key = makeKey(sPlaces, place);
            mStore->writePlace(key, tiles);
            StoredPlace& stored = places.emplace_back(StoredPlace{ .mKey = key, .mTiles = {} });
            for (const StoredTile& tile : tiles) {
                stored.mTiles.push_back(tile.mKey);
            }
        }
        mPlaces = PlaceIndex(places);
        mStore->flush();
    }

    ~Stored() {
        mStore.reset();
        std::error_code ignored;
        std::filesystem::remove_all(mFolder, ignored);
    }

    Stored(const Stored&) = delete;
    Stored& operator=(const Stored&) = delete;
};

/// A place off the disk, whose file the system has in memory.
void readPlace(benchmark::State& state) {
    const Stored stored;
    std::uint64_t place = 0;
    for ([[maybe_unused]] auto _ : state) {
        const TilePack pack = stored.mStore->readPlace(makeKey(sPlaces, place));
        if (pack.find(makeKey(place, 0)) == nullptr) {
            throw std::runtime_error("the store has lost a place");
        }
        place = (place + 1) % sPlaces;
    }
}

/// A tile whose place is in memory, asked for all over them.
void findTile(benchmark::State& state) {
    const Stored stored;
    Resource::CacheBudget budget(Resource::CacheBudget::sUnbounded);
    TileCache cache(stored.mStore.get(), budget, stored.mPlaces);
    for (std::uint64_t place = 0; place < sPlaces; ++place) {
        benchmark::DoNotOptimize(cache.find(makeKey(place, 0)));
    }
    std::uint64_t asked = 0;
    for ([[maybe_unused]] auto _ : state) {
        benchmark::DoNotOptimize(cache.find(makeKey(asked % sPlaces, asked * 7 % sTiles)));
        ++asked;
    }
}
} // namespace

void registerStore() {
    benchmark::RegisterBenchmark("store/place/read", readPlace)->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("store/tile/found", findTile)->Unit(benchmark::kNanosecond);
}
} // namespace Nav::Benches
