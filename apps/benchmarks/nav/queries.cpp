#include <array>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#include <benchmark/benchmark.h> // IWYU pragma: keep: the library's one public header
#include <osg/Vec3f>

#include <apps/components_tests/nav/settings.hpp>
#include <apps/components_tests/nav/smallmesh.hpp>
#include <apps/components_tests/nav/voxelscene.hpp>
#include <components/nav/graph/graphsearch.hpp>
#include <components/nav/mesh/findnearestposition.hpp>
#include <components/nav/mesh/findpath.hpp>
#include <components/nav/mesh/findrandompointaroundcircle.hpp>
#include <components/nav/mesh/navmesh.hpp>
#include <components/nav/mesh/pathrequest.hpp>
#include <components/nav/mesh/raycast.hpp>
#include <components/nav/tile/makegraphtile.hpp>
#include <components/nav/tile/settingsutils.hpp>
#include <components/nav/tile/tilearea.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/reach.hpp>

#include "benches.hpp"

namespace Nav::Benches {
namespace {
using Tests::at;

/// How many tiles play holds at the most.
constexpr std::int32_t sTilesMost = 1024;

/// A floor full of pillars over all a mesh holds in play, and a ledge over its middle tile that nothing leads to.
struct Yard {
    BuildSettings mSettings = Tests::makeGameSettings();
    NavMesh mMesh{ mSettings, Tests::makeSettings().mDetour, sTilesMost };
    TileMesh mFloor;
    TileMesh mUnderLedge;
    std::vector<osg::Vec3f> mPath;
    std::size_t mTiles = 0;

    Yard() {
        Tests::VoxelScene floor;
        floor.addFloor({ -16, 144 }, { -16, 144 }, 0);
        for (std::int32_t x = 0; x < 128; x += 32) {
            for (std::int32_t y = 0; y < 128; y += 32) {
                floor.addWall({ x + 12, x + 20 }, { y + 12, y + 20 }, { 0, 60 });
            }
        }
        mFloor = Tests::build(floor);
        floor.addFloor({ 20, 100 }, { 20, 100 }, 80);
        mUnderLedge = Tests::build(floor);

        const TileArea area{ .mCentre = { 0, 0 },
            .mReach = TileReach::holdingAtMost(sTilesMost),
            .mLoaded = { .mBegin = { -100, -100 }, .mEnd = { 100, 100 } } };
        mMesh.setArea(area);
        const TileRange range = area.getRange();
        for (std::int32_t x = range.mBegin.x(); x < range.mEnd.x(); ++x) {
            for (std::int32_t y = range.mBegin.y(); y < range.mEnd.y(); ++y) {
                if (area.contains({ x, y })) {
                    put({ x, y }, x == 0 && y == 0 ? mUnderLedge : mFloor);
                    ++mTiles;
                }
            }
        }
    }

    void put(const TilePosition& tile, const TileMesh& mesh) {
        auto made = makeGraphTile(mesh, {}, Tests::sPerson, tile, mSettings);
        if (!made.isOk()) {
            throw std::runtime_error("a tile of the yard cannot be made");
        }
        mMesh.put(std::move(made.value()));
    }

    FoundPath find(const osg::Vec3f& start, const osg::Vec3f& end, const Reach reach) {
        const PathRequest request{ .mStart = start, .mEnd = end, .mReach = reach, .mInclude = Flag_walk };
        return findPath(*mMesh.query(), mSettings, at(4, 4, 10), request, mPath);
    }
};

/// In the middle of the ledge, 80 voxels over the floor.
const osg::Vec3f sLedge = at(60, 60, 80);

/// How far a creature told to travel still sets out, 7,168 units, there and back over the yard: eight places no two of
/// which see the pillars alike.
std::array<osg::Vec3f, 8> getPlaces() {
    std::array<osg::Vec3f, 8> places;
    for (std::size_t i = 0; i < places.size(); ++i) {
        const auto step = static_cast<float>(i);
        places[i] = at((i % 2 == 0 ? -1.0f : 1.0f) * (380 + 11 * step), -300 + 97 * step);
    }
    return places;
}

void addPath(const char* const name, const Reach reach, const bool toLedge) {
    benchmark::RegisterBenchmark(name, [=](benchmark::State& state) {
        Yard yard;
        const std::array places = getPlaces();
        std::size_t points = 0;
        for ([[maybe_unused]] auto _ : state) {
            points = 0;
            for (std::size_t i = 0; i < places.size(); ++i) {
                const osg::Vec3f& end = toLedge ? sLedge : places[(i + 1) % places.size()];
                benchmark::DoNotOptimize(yard.find(places[i], end, reach));
                points += yard.mPath.size();
            }
        }
        state.counters["per"] = static_cast<double>(places.size());
        state.counters["points"] = static_cast<double>(points) / static_cast<double>(places.size());
        state.counters["tiles"] = static_cast<double>(yard.mTiles);
    })->Unit(benchmark::kMicrosecond);
}

/// A tile put again, and the first question after it, which numbers the islands anew.
void putAndAsk(benchmark::State& state) {
    Yard yard;
    const std::array places = getPlaces();
    for ([[maybe_unused]] auto _ : state) {
        yard.put({ 1, 0 }, yard.mFloor);
        benchmark::DoNotOptimize(yard.find(places[0], sLedge, Reach::Goal));
    }
}

/// Runs `ask(query, place)` for each of the places, in the mesh's units.
template <class Ask>
void addPlace(const char* const name, const Ask& ask) {
    benchmark::RegisterBenchmark(name, [=](benchmark::State& state) {
        const Yard yard;
        std::array places = getPlaces();
        for (osg::Vec3f& place : places) {
            place = toNavMeshCoordinates(yard.mSettings, place);
        }
        const osg::Vec3f reach = toNavMeshCoordinates(yard.mSettings, at(16, 16, 40));
        for ([[maybe_unused]] auto _ : state) {
            for (std::size_t i = 0; i < places.size(); ++i) {
                benchmark::DoNotOptimize(ask(yard.mMesh.query()->mWhole, reach, places[i], places[(i + 2) % 8]));
            }
        }
        state.counters["per"] = static_cast<double>(places.size());
    })->Unit(benchmark::kMicrosecond);
}

float roll() {
    thread_local std::minstd_rand random(1);
    return std::uniform_real_distribution<float>(0, 0.999f)(random);
}
} // namespace

void registerQueries() {
    addPath("queries/path", Reach::Goal, false);
    addPath("queries/pathOutOfReach", Reach::Goal, true);
    addPath("queries/pathToNearest", Reach::Nearest, true);
    benchmark::RegisterBenchmark("queries/putAndAsk", putAndAsk)->Unit(benchmark::kMicrosecond);
    addPlace(
        "queries/nearest", [](GraphSearch& query, const osg::Vec3f& reach, const osg::Vec3f& place, const osg::Vec3f&) {
            return findNearestPosition(query, place, reach, Flag_walk);
        }
    );
    addPlace(
        "queries/ray",
        [](GraphSearch& query, const osg::Vec3f& reach, const osg::Vec3f& place, const osg::Vec3f& other) {
            return raycast(query, reach, place, other, Flag_walk);
        }
    );
    addPlace(
        "queries/randomPoint",
        [](GraphSearch& query, const osg::Vec3f& reach, const osg::Vec3f& place, const osg::Vec3f&) {
            return findRandomPointAroundCircle(query, reach, place, 20, Flag_walk, roll);
        }
    );
}
} // namespace Nav::Benches
