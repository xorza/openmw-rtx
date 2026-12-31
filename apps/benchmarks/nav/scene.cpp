#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <BulletCollision/CollisionShapes/btBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btScaledBvhTriangleMeshShape.h>
#include <BulletCollision/CollisionShapes/btTriangleMesh.h>
#include <benchmark/benchmark.h> // IWYU pragma: keep: the library's one public header

#include <apps/components_tests/nav/voxelscene.hpp>
#include <components/nav/scene/scene.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/tile/tileposition.hpp>
#include <components/nav/types/heightfieldshape.hpp>
#include <components/nav/types/objectid.hpp>
#include <components/nav/types/objectplacement.hpp>

#include "benches.hpp"

namespace Nav::Benches {
namespace {
constexpr std::int32_t sCellSize = 8192;

/// The heights along a cell's side.
constexpr std::size_t sLandSize = 65;

/// A house or a rock of the content's by the count of its triangles: a dome of 144.
struct Dome {
    btTriangleMesh mTriangles;
    std::unique_ptr<btBvhTriangleMeshShape> mMesh;
    std::shared_ptr<const btCollisionShape> mShape;

    Dome() {
        constexpr std::int32_t around = 12;
        constexpr std::int32_t up = 6;
        const auto at = [](const std::int32_t turn, const std::int32_t step) {
            const float angle = static_cast<float>(turn) * 6.2831853f / static_cast<float>(around);
            const float rise = static_cast<float>(step) * 1.5707963f / static_cast<float>(up);
            return btVector3(
                200 * std::cos(rise) * std::cos(angle), 200 * std::cos(rise) * std::sin(angle), 250 * std::sin(rise)
            );
        };
        for (std::int32_t turn = 0; turn < around; ++turn) {
            for (std::int32_t step = 0; step < up; ++step) {
                mTriangles.addTriangle(at(turn, step), at(turn + 1, step), at(turn + 1, step + 1));
                mTriangles.addTriangle(at(turn, step), at(turn + 1, step + 1), at(turn, step + 1));
            }
        }
        mMesh = std::make_unique<btBvhTriangleMeshShape>(&mTriangles, true);
        mShape = std::make_shared<btScaledBvhTriangleMeshShape>(mMesh.get(), btVector3(1, 1, 1));
    }
};

btTransform placeObject(const std::int32_t number, const float lift) {
    // Spread over the nine cells by two steps that share no factor with their side.
    const auto x = static_cast<float>(number * 1801 % (3 * sCellSize) - sCellSize);
    const auto y = static_cast<float>(number * 7433 % (3 * sCellSize) - sCellSize);
    return btTransform(btQuaternion(btVector3(0, 0, 1), static_cast<float>(number)), btVector3(x, y, lift));
}

/// A town: nine cells of land and water, and 900 objects over them, as a large town has.
struct Town {
    static constexpr std::int32_t sObjects = 900;

    Dome mDome;
    ObjectShape mShape{ .mGround = mDome.mShape };
    std::vector<float> mHeights;
    Scene mScene{ Tests::makeGameSettings(), std::chrono::nanoseconds::zero() };

    Town() {
        for (std::size_t y = 0; y < sLandSize; ++y) {
            for (std::size_t x = 0; x < sLandSize; ++x) {
                mHeights.push_back(
                    120 * std::sin(static_cast<float>(x) * 0.19634954f) * std::sin(static_cast<float>(y) * 0.19634954f)
                );
            }
        }
        SceneEdit edit = mScene.edit();
        for (std::int32_t x = -1; x <= 1; ++x) {
            for (std::int32_t y = -1; y <= 1; ++y) {
                edit.addHeights(
                    { x, y }, sCellSize, HeightfieldSurface{ .mHeights = mHeights.data(), .mSize = sLandSize }
                );
                edit.addWater({ x, y }, sCellSize, -60);
            }
        }
        for (std::int32_t i = 0; i < sObjects; ++i) {
            edit.add(ObjectId(static_cast<std::size_t>(i) + 1), mShape, placeObject(i, 0), ObjectPlacement::Placed);
        }
    }
};

/// A tile of the town's middle cell, at the average.
void gather(benchmark::State& state) {
    const Town town;
    Scene::GatherBuffers buffers;
    TileGeometry geometry;
    std::size_t triangles = 0;
    std::size_t tiles = 0;
    for ([[maybe_unused]] auto _ : state) {
        triangles = 0;
        tiles = 0;
        for (std::int32_t x = 0; x < 9; ++x) {
            for (std::int32_t y = 0; y < 9; ++y) {
                benchmark::DoNotOptimize(town.mScene.gather({ x, y }, buffers, geometry));
                triangles += geometry.mAreas.size();
                ++tiles;
            }
        }
    }
    state.counters["per"] = static_cast<double>(tiles);
    state.counters["triangles"] = static_cast<double>(triangles) / static_cast<double>(tiles);
}

/// An object of the town told of somewhere else, and at rest there.
void edit(benchmark::State& state) {
    Town town;
    std::vector<TileRange> changed;
    std::int32_t moved = 0;
    for ([[maybe_unused]] auto _ : state) {
        SceneEdit scene = town.mScene.edit();
        const std::int32_t number = moved % Town::sObjects;
        scene.move(
            ObjectId(static_cast<std::size_t>(number) + 1),
            placeObject(number, static_cast<float>(1 + moved / Town::sObjects % 2) * 50)
        );
        scene.settle(std::chrono::nanoseconds(1));
        scene.takeChanged(changed);
        ++moved;
    }
}
} // namespace

void registerScene() {
    benchmark::RegisterBenchmark("scene/gather", gather)->Unit(benchmark::kMicrosecond);
    benchmark::RegisterBenchmark("scene/edit", edit)->Unit(benchmark::kMicrosecond);
}
} // namespace Nav::Benches
