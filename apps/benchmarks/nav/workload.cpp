#include "workload.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <stdexcept>
#include <utility>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include <apps/components_tests/nav/voxelscene.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/types/areatype.hpp>

namespace Nav::Benches {
namespace {
/// Between two heights of the content's land.
constexpr float sLandStep = 128.0f;

/// Ground in the game's units from a tile's corner, whose tile and border reach from -109 to 979.
class Ground {
public:
    /// The ten by nine squares of land that reach into a tile, as high as `height` answers.
    template <class Height>
    void addLand(const Height& height) {
        const auto at = [&](const std::int32_t x, const std::int32_t y) {
            const osg::Vec2f where(static_cast<float>(x) * sLandStep - 160, static_cast<float>(y) * sLandStep - 128);
            return osg::Vec3f(where.x(), where.y(), height(where.x(), where.y()));
        };
        for (std::int32_t x = 0; x < 10; ++x) {
            for (std::int32_t y = 0; y < 9; ++y) {
                addQuad({ at(x, y), at(x + 1, y), at(x + 1, y + 1), at(x, y + 1) }, mLand);
            }
        }
    }

    /// Twelve triangles.
    void addBox(const osg::Vec3f& least, const osg::Vec3f& most) {
        const auto at = [&](const bool x, const bool y, const bool z) {
            return osg::Vec3f(x ? most.x() : least.x(), y ? most.y() : least.y(), z ? most.z() : least.z());
        };
        addQuad(
            { at(false, false, true), at(true, false, true), at(true, true, true), at(false, true, true) }, mObjects
        );
        addQuad(
            { at(false, true, false), at(true, true, false), at(true, false, false), at(false, false, false) }, mObjects
        );
        addQuad(
            { at(false, false, false), at(true, false, false), at(true, false, true), at(false, false, true) }, mObjects
        );
        addQuad(
            { at(true, true, false), at(false, true, false), at(false, true, true), at(true, true, true) }, mObjects
        );
        addQuad(
            { at(false, true, false), at(false, false, false), at(false, false, true), at(false, true, true) }, mObjects
        );
        addQuad(
            { at(true, false, false), at(true, true, false), at(true, true, true), at(true, false, true) }, mObjects
        );
    }

    /// `count` boxes `size` wide and `height` high that stand on `floor` in rows over a square `side` wide at `corner`.
    template <class Floor>
    void addBoxes(
        const std::int32_t count,
        const float size,
        const float height,
        const osg::Vec2f& corner,
        const float side,
        const Floor& floor
    ) {
        const auto across = static_cast<std::int32_t>(std::ceil(std::sqrt(static_cast<float>(count))));
        const float step = side / static_cast<float>(across);
        for (std::int32_t i = 0; i < count; ++i) {
            const std::int32_t row = i / across;
            const float x = corner.x() + static_cast<float>(i % across) * step;
            const float y = corner.y() + static_cast<float>(row) * step;
            const float z = floor(x + size / 2, y + size / 2);
            addBox(osg::Vec3f(x, y, z - 20), osg::Vec3f(x + size, y + size, z + height));
        }
    }

    void addWater(const float level) {
        mGeometry.mWater.push_back(
            { .mMin = osg::Vec2f(-4000, -4000), .mMax = osg::Vec2f(4000, 4000), .mLevel = level }
        );
    }

    CorpusTile take() {
        setGround(mGeometry, mLand, mObjects);
        return CorpusTile{ .mGeometry = std::move(mGeometry), .mSizes = { Tests::sPerson } };
    }

private:
    TileGeometry mGeometry;
    std::vector<GroundTriangle> mLand;
    std::vector<GroundTriangle> mObjects;

    /// Counter-clockwise from above for ground.
    static void addQuad(const std::array<osg::Vec3f, 4>& corners, std::vector<GroundTriangle>& triangles) {
        triangles.push_back({ .mArea = AreaType_ground, .mVertices = { corners[0], corners[2], corners[1] } });
        triangles.push_back({ .mArea = AreaType_ground, .mVertices = { corners[0], corners[3], corners[2] } });
    }
};

float getWaves(const float x, const float y) {
    return 90 * std::sin(x / 210) * std::cos(y / 260) + 30 * std::sin(x / 90 + y / 120);
}

CorpusTile makeHills() {
    const auto height = [](const float x, const float y) { return 500 + 1.3f * getWaves(x, y); };
    Ground ground;
    ground.addLand(height);
    ground.addBoxes(5, 90, 150, osg::Vec2f(100, 500), 400, height);
    ground.addWater(0);
    return ground.take();
}

CorpusTile makeShore() {
    const auto height = [](const float x, const float y) { return (x - 430) * 0.35f + 0.6f * getWaves(x, y); };
    Ground ground;
    ground.addLand(height);
    ground.addBoxes(14, 70, 120, osg::Vec2f(700, -90), 300, height);
    ground.addWater(0);
    return ground.take();
}

CorpusTile makeSeabed() {
    Ground ground;
    ground.addLand([](const float x, const float y) { return -700 + 0.2f * getWaves(x, y); });
    ground.addWater(0);
    return ground.take();
}

CorpusTile makeRoom() {
    const auto floor = [](float, float) { return 0.0f; };
    Ground ground;
    ground.addBox(osg::Vec3f(100, 60, -20), osg::Vec3f(820, 700, 0));
    ground.addBox(osg::Vec3f(100, 60, 300), osg::Vec3f(820, 700, 320));
    ground.addBox(osg::Vec3f(80, 60, 0), osg::Vec3f(100, 700, 300));
    ground.addBox(osg::Vec3f(820, 60, 0), osg::Vec3f(840, 700, 300));
    ground.addBox(osg::Vec3f(100, 40, 0), osg::Vec3f(820, 60, 300));
    ground.addBox(osg::Vec3f(100, 700, 0), osg::Vec3f(820, 720, 300));
    ground.addBoxes(28, 60, 70, osg::Vec2f(120, 80), 640, floor);
    return ground.take();
}

CorpusTile makeCrowd() {
    const auto height = [](const float x, const float y) { return 300 + 0.4f * getWaves(x, y); };
    Ground ground;
    ground.addLand(height);
    ground.addBoxes(16, 80, 260, osg::Vec2f(-20, -20), 1200, height);
    // Low enough to step over.
    ground.addBoxes(144, 30, 25, osg::Vec2f(-90, -90), 1000, height);
    ground.addWater(0);
    return ground.take();
}
} // namespace

std::vector<Workload> readWorkloads() {
    // Before a thread of the bench starts.
    // NOLINTNEXTLINE(concurrency-mt-unsafe): nothing sets a variable here
    if (const char* const path = std::getenv("OPENMW_NAV_BENCH_TILES"); path != nullptr && *path != '\0') {
        auto tiles = readCorpus(path);
        if (!tiles.isOk() || tiles.value().empty()) {
            throw std::runtime_error(
                std::format("OPENMW_NAV_BENCH_TILES={} is no whole corpus: `nav --tiles` writes one", path)
            );
        }
        std::vector<Workload> corpus;
        corpus.push_back({ .mName = "corpus", .mTiles = std::move(tiles.value()) });
        return corpus;
    }
    return {
        { .mName = "hills", .mTiles = { makeHills() } },
        { .mName = "shore", .mTiles = { makeShore() } },
        { .mName = "seabed", .mTiles = { makeSeabed() } },
        { .mName = "room", .mTiles = { makeRoom() } },
        { .mName = "crowd", .mTiles = { makeCrowd() } },
    };
}
} // namespace Nav::Benches
