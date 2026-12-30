#include <cstdint>
#include <utility>

#include <benchmark/benchmark.h> // IWYU pragma: keep: the macros this source registers its benchmarks with

#include <apps/components_tests/nav/voxelscene.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/tile/buildpolygons.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/tile/voxelfield.hpp>

namespace {
using namespace Nav;
using namespace Nav::Tests;

/// Slopes, pillars and a pool: a tile in the middle of what the game's come to.
VoxelScene makeScene() {
    VoxelScene scene;
    for (std::int32_t at = -16; at < 144; at += 8) {
        for (std::int32_t across = -16; across < 144; across += 8) {
            const float rise = (at + across) % 16 == 0 ? 0.5f : -0.5f;
            const std::int32_t height = rise > 0.0f ? 20 : 24;
            scene.addSlope({ at, at + 8 }, { across, across + 8 }, height + (across < 32 ? -30 : 0), rise);
        }
    }
    for (std::int32_t at = 8; at < 128; at += 32) {
        for (std::int32_t across = 8; across < 128; across += 32) {
            scene.addWall({ at, at + 6 }, { across, across + 6 }, { 0, 80 });
        }
    }
    scene.addWater(10);
    return scene;
}

void gather(benchmark::State& state) {
    const VoxelScene scene = makeScene();
    for ([[maybe_unused]] auto _ : state) {
        benchmark::DoNotOptimize(scene.gather(0));
    }
}

void digest(benchmark::State& state) {
    const TileGeometry geometry = makeScene().gather(0);
    const BuildSettings settings = makeGameSettings();
    for ([[maybe_unused]] auto _ : state) {
        benchmark::DoNotOptimize(makeTileKey(digestGeometry(geometry, settings), sPerson));
    }
}

void voxels(benchmark::State& state) {
    const TileGeometry geometry = makeScene().gather(0);
    const BuildSettings settings = makeGameSettings();
    for ([[maybe_unused]] auto _ : state) {
        benchmark::DoNotOptimize(fillVoxels(geometry, settings));
    }
}

void polygons(benchmark::State& state) {
    const TileGeometry geometry = makeScene().gather(0);
    const BuildSettings settings = makeGameSettings();
    const auto field = fillVoxels(geometry, settings);
    for ([[maybe_unused]] auto _ : state) {
        benchmark::DoNotOptimize(buildPolygons(field.value(), geometry.mWater, sPerson, settings));
    }
}

void tileBytes(benchmark::State& state) {
    const TileMesh mesh = build(makeScene());
    const BuildSettings settings = makeGameSettings();
    for ([[maybe_unused]] auto _ : state) {
        benchmark::DoNotOptimize(makeTileBytes(mesh, {}, sPerson, TilePosition(3, 5), settings));
    }
}

void parse(benchmark::State& state) {
    const TileMesh mesh = build(makeScene());
    const auto bytes = mesh.getBytes();
    for ([[maybe_unused]] auto _ : state) {
        Misc::ByteBuffer block(bytes.begin(), bytes.end());
        benchmark::DoNotOptimize(TileMesh::parse(std::move(block)));
    }
    state.counters["polygons"] = static_cast<double>(mesh.getPolygonCount());
    state.counters["bytes"] = static_cast<double>(bytes.size());
}
} // namespace

BENCHMARK(gather)->Unit(benchmark::kMicrosecond);
BENCHMARK(digest)->Unit(benchmark::kMicrosecond);
BENCHMARK(voxels)->Unit(benchmark::kMicrosecond);
BENCHMARK(polygons)->Unit(benchmark::kMicrosecond);
BENCHMARK(tileBytes)->Unit(benchmark::kMicrosecond);
BENCHMARK(parse)->Unit(benchmark::kMicrosecond);

BENCHMARK_MAIN();
