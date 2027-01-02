#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include <components/common/locking/mutex.hpp>
#include <components/esm/refid.hpp>

#include "terraingrid.hpp"

namespace osg {
class NodeVisitor;
class Group;
class Stats;
} // namespace osg

namespace Terrain {
class RootNode;
class ViewDataMap;
class ViewData;
struct ViewDataEntry;

class DebugChunkManager;

/// @brief Terrain implementation that loads cells into a Quad Tree, with geometry LOD and texture LOD.
class QuadTreeWorld
    : public TerrainGrid // note: derived from TerrainGrid is only to render default cells (see loadCell)
{
public:
    QuadTreeWorld(
        osg::Group* parent,
        osg::Group* compileRoot,
        Resource::ResourceSystem* resourceSystem,
        Storage* storage,
        std::uint32_t nodeMask,
        std::uint32_t preCompileMask,
        std::uint32_t borderMask,
        std::int32_t compMapResolution,
        float compMapLevel,
        float lodFactor,
        std::int32_t vertexLodMod,
        float maxCompGeometrySize,
        bool debugChunks,
        ESM::RefId worldspace,
        double expiryDelay
    );

    ~QuadTreeWorld() override;

    void accept(osg::NodeVisitor& nv);

    void enable(bool enabled) override;

    void setViewDistance(float distance) override;

    void cacheCell(View* view, std::int32_t x, std::int32_t y) override {}

    /// @note Not thread safe.
    void loadCell(std::int32_t x, std::int32_t y) override;
    /// @note Not thread safe.
    void unloadCell(std::int32_t x, std::int32_t y) override;

    std::unique_ptr<View> createView() override;
    void preload(
        View* view,
        const osg::Vec3f& viewPoint,
        const osg::Vec4i& cellgrid,
        std::atomic<bool>& abort,
        Loading::Reporter& reporter
    ) override;
    void rebuildViews() override;

    void reportStats(std::uint32_t frameNumber, osg::Stats* stats) override;

    class ChunkManager {
    public:
        virtual ~ChunkManager() = default;
        ChunkManager() = default;

        explicit ChunkManager(ESM::RefId worldspace)
            : ChunkManager() {
            mWorldspace = worldspace;
        }

        virtual osg::ref_ptr<osg::Node> getChunk(
            float size,
            const osg::Vec2f& center,
            std::uint8_t lod,
            std::uint32_t lodFlags,
            bool activeGrid,
            const osg::Vec3f& viewPoint,
            bool compile
        ) = 0;

        virtual std::uint32_t getNodeMask() { return 0; }

        void setViewDistance(float viewDistance) { mViewDistance = viewDistance; }

        float getViewDistance() const { return mViewDistance; }

        // Automatically set by addChunkManager based on getViewDistance()
        std::uint32_t getMaxLodLevel() const { return mMaxLodLevel; }

        void setMaxLodLevel(std::uint32_t level) { mMaxLodLevel = level; }

    protected:
        ESM::RefId mWorldspace = ESM::RefId();

    private:
        float mViewDistance = 0.f;
        std::uint32_t mMaxLodLevel = ~0u;
    };

    void addChunkManager(ChunkManager*);

private:
    void ensureQuadTreeBuilt();
    void loadRenderingNode(
        ViewDataEntry& entry,
        ViewData* vd,
        float cellWorldSize,
        const osg::Vec4i& gridbounds,
        bool compile
    );

    osg::ref_ptr<RootNode> mRootNode;

    std::unique_ptr<ViewDataMap> mViewDataMap;

    std::vector<ChunkManager*> mChunkManagers;

    Mutex mQuadTreeMutex{ "quad tree" };
    bool mQuadTreeBuilt = false;
    float mLodFactor;
    std::int32_t mVertexLodMod;
    float mViewDistance;
    float mMinSize;
    bool mDebugTerrainChunks;
    std::unique_ptr<DebugChunkManager> mDebugChunkManager;
};

} // namespace Terrain
