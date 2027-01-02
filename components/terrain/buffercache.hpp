#pragma once

#include <cstdint>
#include <map>

#include <osg/Array>
#include <osg/PrimitiveSet>
#include <osg/ref_ptr>

#include <components/common/locking/mutex.hpp>

namespace Terrain {

/// @brief Implements creation and caching of vertex buffers for terrain chunks.
class BufferCache {
public:
    /// @param flags first 4*4 bits are LOD deltas on each edge, respectively (4 bits each)
    ///              next 4 bits are LOD level of the index buffer (LOD 0 = don't omit any vertices)
    /// @note Thread safe.
    osg::ref_ptr<osg::DrawElements> getIndexBuffer(std::uint32_t numVerts, std::uint32_t flags);

    /// @note Thread safe.
    osg::ref_ptr<osg::Vec2Array> getUVBuffer(std::uint32_t numVerts);

    void clearCache();

    void releaseGLObjects(osg::State* state);

private:
    // Index buffers are shared across terrain batches where possible. There is one index buffer for each
    // combination of LOD deltas and index buffer LOD we may need.
    std::map<std::pair<std::int32_t, std::int32_t>, osg::ref_ptr<osg::DrawElements>> mIndexBufferMap;
    Mutex mIndexBufferMutex{ "terrain indices" };

    std::map<std::int32_t, osg::ref_ptr<osg::Vec2Array>> mUvBufferMap;
    Mutex mUvBufferMutex{ "terrain coordinates" };
};

} // namespace Terrain
