#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include <benchmark/benchmark.h> // IWYU pragma: keep: the library's one public header

#include <apps/components_tests/nav/voxelscene.hpp>
#include <components/contentstore/key.hpp>
#include <components/misc/hashstate.hpp>
#include <components/misc/parallel.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/tile/buildpolygons.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/tilebytes.hpp>
#include <components/nav/tile/tilemesh.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/tile/voxelfield.hpp>
#include <components/platform/process.hpp>

#include "benches.hpp"
#include "workload.hpp"

namespace Nav::Benches {
namespace {
/// A tile of a workload with all that its stages take, each made once ahead of the time.
struct Built {
    std::optional<VoxelField> mField;

    /// One a size of the tile.
    std::vector<TileMesh> mMeshes;
};

struct Prepared {
    std::shared_ptr<const Workload> mWorkload;
    BuildSettings mSettings = Tests::makeGameSettings();
    std::vector<Built> mBuilt;
    std::size_t mMeshes = 0;
    std::size_t mWalkable = 0;
    std::size_t mTriangles = 0;
    std::size_t mPolygons = 0;

    /// The workload's digest, and that of every byte built of it.
    std::string mLabel;
};

TileBytes makeBytes(
    const TileMesh& mesh,
    const CorpusTile& tile,
    const std::size_t size,
    const BuildSettings& settings
) {
    auto bytes = makeTileBytes(mesh, tile.mGeometry.mLinks, tile.mSizes[size], TilePosition(3, 5), settings);
    if (!bytes.isOk()) {
        throw std::runtime_error("a tile of the workload has no bytes");
    }
    return std::move(bytes.value());
}

std::string spell(const Misc::HashState& digest) {
    return std::format("{:016x}", digest.getWords()[0]);
}

std::shared_ptr<const Prepared> prepare(std::shared_ptr<const Workload> workload) {
    auto prepared = std::make_shared<Prepared>();
    prepared->mWorkload = std::move(workload);
    const std::vector<CorpusTile>& tiles = prepared->mWorkload->mTiles;
    const BuildSettings& settings = prepared->mSettings;
    prepared->mBuilt.resize(tiles.size());
    Misc::runInParallel(
        "prepare", tiles.size(), Misc::Hands::Every, std::stop_token{}, [] { return 0; },
        [&](const std::size_t at) {
            Built& built = prepared->mBuilt[at];
            auto field = fillVoxels(tiles[at].mGeometry, settings);
            if (!field.isOk()) {
                throw std::runtime_error("a tile of the workload has no voxels");
            }
            for (const AgentVoxels& size : tiles[at].mSizes) {
                auto mesh = buildPolygons(field.value(), tiles[at].mGeometry.mWater, size, settings);
                if (!mesh.isOk()) {
                    throw std::runtime_error("a tile of the workload has no polygons");
                }
                built.mMeshes.push_back(std::move(mesh.value()));
            }
            built.mField.emplace(std::move(field.value()));
        }
    );

    Misc::HashState given;
    Misc::HashState made;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
        given.add(digestGeometry(tiles[i].mGeometry, settings).mHash);
        for (std::size_t size = 0; size < tiles[i].mSizes.size(); ++size) {
            const AgentVoxels& walker = tiles[i].mSizes[size];
            given.add(walker);
            const TileMesh& mesh = prepared->mBuilt[i].mMeshes[size];
            made.add(mesh.getBytes());
            ++prepared->mMeshes;
            prepared->mTriangles += tiles[i].mGeometry.mAreas.size();
            prepared->mPolygons += mesh.getPolygonCount();
            if (!mesh.isEmpty()) {
                const TileBytes bytes = makeBytes(mesh, tiles[i], size, settings);
                made.add(std::as_bytes(std::span(bytes.mData.get(), static_cast<std::size_t>(bytes.mSize))));
                ++prepared->mWalkable;
            }
        }
    }
    prepared->mLabel = spell(given) + ' ' + spell(made);
    return prepared;
}

/// Each takes the tile numbered `at` through one stage.
struct DigestStage {
    static constexpr const char* sName = "digest";

    static std::size_t count(const Prepared& prepared) { return prepared.mBuilt.size(); }

    static void run(const Prepared& prepared, const std::size_t at) {
        benchmark::DoNotOptimize(digestGeometry(prepared.mWorkload->mTiles[at].mGeometry, prepared.mSettings));
    }
};

struct VoxelsStage {
    static constexpr const char* sName = "voxels";

    static std::size_t count(const Prepared& prepared) { return prepared.mBuilt.size(); }

    static void run(const Prepared& prepared, const std::size_t at) {
        benchmark::DoNotOptimize(fillVoxels(prepared.mWorkload->mTiles[at].mGeometry, prepared.mSettings));
    }
};

struct PolygonsStage {
    static constexpr const char* sName = "polygons";

    static std::size_t count(const Prepared& prepared) { return prepared.mMeshes; }

    static void run(const Prepared& prepared, const std::size_t at) {
        const CorpusTile& tile = prepared.mWorkload->mTiles[at];
        for (const AgentVoxels& size : tile.mSizes) {
            benchmark::DoNotOptimize(
                buildPolygons(*prepared.mBuilt[at].mField, tile.mGeometry.mWater, size, prepared.mSettings)
            );
        }
    }
};

struct BytesStage {
    static constexpr const char* sName = "bytes";

    static std::size_t count(const Prepared& prepared) { return prepared.mWalkable; }

    static void run(const Prepared& prepared, const std::size_t at) {
        const std::vector<TileMesh>& meshes = prepared.mBuilt[at].mMeshes;
        for (std::size_t size = 0; size < meshes.size(); ++size) {
            if (!meshes[size].isEmpty()) {
                benchmark::DoNotOptimize(
                    makeBytes(meshes[size], prepared.mWorkload->mTiles[at], size, prepared.mSettings)
                );
            }
        }
    }
};

template <class Stage>
void addStage(const std::shared_ptr<const Prepared>& prepared) {
    const std::string name = std::format("tiles/{}/{}", Stage::sName, prepared->mWorkload->mName);
    const auto run = [prepared](benchmark::State& state) {
        const std::size_t tiles = prepared->mBuilt.size();
        // Each thread from a place of its own, so no two build one tile side by side.
        const std::size_t first
            = tiles * static_cast<std::size_t>(state.thread_index()) / static_cast<std::size_t>(state.threads());
        for ([[maybe_unused]] auto _ : state) {
            for (std::size_t i = 0; i < tiles; ++i) {
                Stage::run(*prepared, (first + i) % tiles);
            }
        }
        state.counters["per"]
            = benchmark::Counter(static_cast<double>(Stage::count(*prepared)), benchmark::Counter::kAvgThreads);
        if (state.thread_index() == 0) {
            const auto meshes = static_cast<double>(prepared->mMeshes);
            state.counters["triangles"] = static_cast<double>(prepared->mTriangles) / meshes;
            state.counters["polygons"] = static_cast<double>(prepared->mPolygons) / meshes;
            state.SetLabel(prepared->mLabel);
        }
    };
    benchmark::RegisterBenchmark(name, run)->Unit(benchmark::kMicrosecond)->UseRealTime();
    benchmark::RegisterBenchmark(name, run)
        ->Unit(benchmark::kMicrosecond)
        ->UseRealTime()
        ->Threads(static_cast<std::int32_t>(Platform::Process::usableCpuCount()));
}
} // namespace

void registerTileBuild(std::shared_ptr<const Workload> workload) {
    const std::shared_ptr<const Prepared> prepared = prepare(std::move(workload));
    addStage<DigestStage>(prepared);
    addStage<VoxelsStage>(prepared);
    addStage<PolygonsStage>(prepared);
    addStage<BytesStage>(prepared);
}
} // namespace Nav::Benches
