#include "tilekey.hpp"

#include <cstdint>
#include <span>

#include <glm/gtc/type_ptr.hpp>

#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/nav/tile/tilegeometry.hpp>
#include <components/nav/types/areatype.hpp>

#include "tilestore.hpp"

namespace Nav {
void addSettings(ContentStore::Digest& digest, const BuildSettings& settings) {
    // Each a run of its own, so no struct's padding reaches the key.
    digest.add(settings.mCellHeight);
    digest.add(settings.mCellSize);
    digest.add(settings.mDetailSampleDist);
    digest.add(settings.mDetailSampleMaxError);
    digest.add(settings.mMaxClimb);
    digest.add(settings.mMaxSimplificationError);
    digest.add(settings.mMaxSlope);
    digest.add(settings.mRecastScaleFactor);
    digest.add(settings.mBorderSize);
    digest.add(settings.mMaxEdgeLen);
    digest.add(settings.mMaxVertsPerPoly);
    digest.add(settings.mRegionMinArea);
    digest.add(settings.mTileSize);
}

ContentStore::Key digestGeometry(const TileGeometry& geometry, const BuildSettings& settings) {
    // Corpus selection depends on this key. Keep the ground's format independent of the tiles made from it.
    constexpr std::uint32_t groundVersion = 9;
    ContentStore::Digest digest("navmesh ground", groundVersion);
    addSettings(digest, settings);

    // The triangles themselves, whatever made them: a model's file, where its object stands, a part's pose.
    digest.add(
        geometry.mVertices.empty()
            ? std::span<const float>()
            : std::span(glm::value_ptr(geometry.mVertices.front()), 3 * geometry.mVertices.size())
    );
    digest.add(std::span<const std::int32_t>(geometry.mIndices));
    digest.add(std::span<const AreaType>(geometry.mAreas));
    digest.add(geometry.mLandTriangles);
    digest.add(std::span<const WaterPlane>(geometry.mWater));
    return digest.getKey();
}

ContentStore::Key makeTileKey(const ContentStore::Key& geometry, const AgentVoxels& size) {
    ContentStore::Digest digest("navmesh tile", TileStore::sVersion);
    digest.add(geometry.mHash);
    digest.add(size.mRadius);
    digest.add(size.mHeight);
    digest.add(size.mSwimDepth);
    return digest.getKey();
}

ContentStore::Key makePlaceKey(const std::span<const ContentStore::Key> tiles) {
    ContentStore::Digest digest("navmesh place", TileStore::sVersion);
    digest.add(tiles);
    return digest.getKey();
}
} // namespace Nav
