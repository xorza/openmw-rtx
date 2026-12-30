#include <cstdint>
#include <utility>
#include <vector>

#include <benchmark/benchmark.h> // IWYU pragma: keep: the macros this source registers its benchmarks with
#include <osg/Vec3f>

#include <apps/components_tests/nav/smallmesh.hpp>
#include <components/nav/mesh/findpath.hpp>
#include <components/nav/mesh/pathrequest.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/flags.hpp>
#include <components/nav/types/reach.hpp>

namespace {
using namespace Nav;
using namespace Nav::Tests;

/// A floor full of pillars, five tiles by five less the corners, and a ledge over its last tile that nothing leads to.
struct Yard : SmallMesh {
    VoxelScene mFloor;
    VoxelScene mUnderLedge;
    std::vector<osg::Vec3f> mPath;

    Yard() {
        mFloor.addFloor({ -16, 144 }, { -16, 144 }, 0);
        for (std::int32_t x = 0; x < 128; x += 32) {
            for (std::int32_t y = 0; y < 128; y += 32) {
                mFloor.addWall({ x + 12, x + 20 }, { y + 12, y + 20 }, { 0, 60 });
            }
        }
        mUnderLedge = mFloor;
        mUnderLedge.addFloor({ 20, 100 }, { 20, 100 }, 80);
        for (std::int32_t x = -2; x <= 2; ++x) {
            for (std::int32_t y = -2; y <= 2; ++y) {
                put({ x, y }, x == 2 && y == 0 ? mUnderLedge : mFloor);
            }
        }
    }

    void find(benchmark::State& state, const osg::Vec3f& end, const Reach reach) {
        const PathRequest request{ .mStart = at(-250, 2), .mEnd = end, .mReach = reach, .mInclude = Flag_walk };
        for ([[maybe_unused]] auto _ : state) {
            benchmark::DoNotOptimize(findPath(*mMesh.query(), mSettings, at(4, 4, 10), request, mPath));
        }
        state.counters["points"] = static_cast<double>(mPath.size());
    }
};

void goalInReach(benchmark::State& state) {
    Yard().find(state, at(380, 2), Reach::Goal);
}

void goalOutOfReach(benchmark::State& state) {
    Yard().find(state, at(316, 60, 80), Reach::Goal);
}

void nearestToOneOutOfReach(benchmark::State& state) {
    Yard().find(state, at(316, 60, 80), Reach::Nearest);
}

/// A tile put again, and the first question after it, which numbers the islands anew.
void tilePutAndAsked(benchmark::State& state) {
    Yard yard;
    const PathRequest request{ .mStart = at(-250, 2), .mEnd = at(316, 60, 80), .mInclude = Flag_walk };
    const TileMesh mesh = build(yard.mFloor);
    for ([[maybe_unused]] auto _ : state) {
        auto bytes = makeTileBytes(mesh, {}, sPerson, { 0, 0 }, yard.mSettings);
        yard.mMesh.put({ 0, 0 }, std::move(bytes.value()));
        benchmark::DoNotOptimize(findPath(*yard.mMesh.query(), yard.mSettings, at(4, 4, 10), request, yard.mPath));
    }
}

void tileBytesAlone(benchmark::State& state) {
    const Yard yard;
    const TileMesh mesh = build(yard.mFloor);
    for ([[maybe_unused]] auto _ : state) {
        benchmark::DoNotOptimize(makeTileBytes(mesh, {}, sPerson, { 0, 0 }, yard.mSettings));
    }
}
} // namespace

BENCHMARK(goalInReach)->Unit(benchmark::kMicrosecond);
BENCHMARK(goalOutOfReach)->Unit(benchmark::kMicrosecond);
BENCHMARK(nearestToOneOutOfReach)->Unit(benchmark::kMicrosecond);
BENCHMARK(tilePutAndAsked)->Unit(benchmark::kMicrosecond);
BENCHMARK(tileBytesAlone)->Unit(benchmark::kMicrosecond);

BENCHMARK_MAIN();
