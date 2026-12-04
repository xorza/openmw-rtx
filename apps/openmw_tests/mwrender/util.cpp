#include <memory>

#include <gtest/gtest.h>

#include <osg/Group>
#include <osg/StateAttribute>
#include <osg/Texture2D>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/ddsfile.hpp>
#include <apps/components_tests/rtx/support/derivedheaders.hpp>
#include <apps/openmw/mwrender/util.hpp>
#include <components/resource/imageheader.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/testing/util.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender
{
    namespace
    {
        /// **An effect's particle texture is a header where a model's own textures are**: hung on a node under a
        /// renderer that reads texels itself, the texture `overrideTexture` binds holds the file's header by its
        /// corrected name; asked as an image, it held its texels and was read at every cast that followed a header
        /// of the same file being let go of.
        TEST(MWRenderUtilTest, anEffectsParticleTextureIsAHeaderWhereAModelsTexturesAre)
        {
            TestingOpenMW::VFSTestFile file(Rtx::Testing::ddsDxt1(8, 8, 3, 0x55));
            const std::unique_ptr<VFS::Manager> vfs
                = TestingOpenMW::createTestVFS({ { VFS::Path::NormalizedView("textures/vfx_fire.dds"), &file } });
            Resource::ResourceSystem resources(vfs.get(), 5.0, nullptr);
            const Rtx::Testing::DerivedHeaders derived(*resources.getImageManager());

            const osg::ref_ptr<osg::Group> node = new osg::Group;
            overrideTexture(VFS::Path::NormalizedView("vfx_fire.tga"), &resources, *node);

            ASSERT_NE(node->getStateSet(), nullptr);
            const auto* const texture = dynamic_cast<const osg::Texture2D*>(
                node->getStateSet()->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
            ASSERT_NE(texture, nullptr);
            ASSERT_NE(texture->getImage(), nullptr);
            EXPECT_TRUE(Resource::isHeader(*texture->getImage()));
            EXPECT_EQ(texture->getImage()->getFileName(), "textures/vfx_fire.dds");
            EXPECT_EQ(texture->getImage()->s(), 8);
        }
    }
}
