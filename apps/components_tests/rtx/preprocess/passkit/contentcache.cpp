#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <osg/GL>
#include <osg/Texture> // IWYU pragma: keep: the S3TC and BPTC formats, which Windows's gl.h lacks

#include <apps/components_tests/rtx/support/doubledcard.hpp>
#include <components/contentstore/key.hpp>
#include <components/contentstore/store.hpp>
#include <components/disk/filesystem.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/preprocess/passkit/contentcache.hpp>
#include <components/rtx/preprocess/shape/shapepass.hpp>
#include <components/rtx/shaders/tangent.h>
#include <components/testing/util.hpp>
#include <components/threads/threadsystem.hpp>

namespace Rtx {
namespace {
/// **A kept shape is handed back whole**: the pass hands over its normals as their words read back
/// (`ShapePass::run`), which the codec keeps exactly, so a run and a later hit hand the mesh table one
/// output. (0.5, 0.25, −1)'s word read back is unit and reads back to itself.
TEST(RtxContentCacheTest, aKeptShapeIsHandedBackWhole) {
    Threads::ThreadSystem threads(2);
    Disk::FileSystem disk;
    ContentStore::Store store(threads, disk, TestingOpenMW::currentTestDirPath() / "store", sContentStorePolicy);
    ContentCache cache(&store);
    const ShapePass::Input input{
        .mPositions = Testing::sDoubledCard, .mTriangles = Testing::sDoubledCardTriangles, .mSplits = true
    };
    const ContentStore::Key key{ .mHash = { 1, 2 } };

    const glm::vec3 rounded = Shaders::unpackNormal(Shaders::packNormal(glm::vec3(0.5f, 0.25f, -1.0f)));
    EXPECT_NEAR(glm::length(rounded), 1.0f, 1e-6f);
    std::vector<std::uint32_t> kept{ 0, 1, 2 };
    std::vector<glm::vec3> normals(8, rounded);
    std::vector<std::uint32_t> sources;
    const ShapePass::Output output{ .mKept = kept, .mNormals = normals, .mSources = sources };
    cache.keep<ShapePass>(key, input, output);
    store.flush();

    std::vector<std::uint32_t> foundKept;
    std::vector<glm::vec3> foundNormals;
    std::vector<std::uint32_t> foundSources;
    ShapePass::Output found{ .mKept = foundKept, .mNormals = foundNormals, .mSources = foundSources };
    ASSERT_TRUE(cache.find<ShapePass>(key, input, found));
    EXPECT_EQ(foundNormals, normals);
    EXPECT_EQ(foundKept, kept);
}
} // namespace
} // namespace Rtx
