#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Math>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Matrixf>
#include <osg/PrimitiveSet>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Texture2D>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/image.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/environment/starmesh.hpp>
#include <components/rtx/preprocess/threadcontent.hpp>
#include <components/rtx/scene/rowhold.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/shaders/look.h>
#include <components/rtx/shaders/sky.h>
#include <components/rtx/world/nightsky.hpp>
#include <components/rtx/world/skycontent.hpp>

namespace Rtx
{
    namespace
    {
        /// A patch of sky around `towards`, unit, a tenth of a radian across: four corners, one
        /// sheet laid once over them, two triangles.
        osg::ref_ptr<osg::Geometry> patchAround(const osg::Vec3f& towards, const osg::Vec3f& side)
        {
            const osg::Vec3f up = towards ^ side;
            osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
            osg::ref_ptr<osg::Vec2Array> coords = new osg::Vec2Array;
            for (const osg::Vec2f corner :
                { osg::Vec2f(-1, -1), osg::Vec2f(1, -1), osg::Vec2f(1, 1), osg::Vec2f(-1, 1) })
            {
                vertices->push_back((towards + side * (0.05f * corner.x()) + up * (0.05f * corner.y())) * 1000.0f);
                coords->push_back((corner + osg::Vec2f(1.0f, 1.0f)) * 0.5f);
            }

            osg::ref_ptr<osg::Geometry> patch = new osg::Geometry;
            patch->setVertexArray(vertices);
            patch->setTexCoordArray(0, coords, osg::Array::BIND_PER_VERTEX);
            osg::ref_ptr<osg::DrawElementsUShort> triangles = new osg::DrawElementsUShort(GL_TRIANGLES);
            for (const std::uint16_t index : std::array<std::uint16_t, 6>{ 0, 1, 2, 0, 2, 3 })
                triangles->push_back(index);
            patch->addPrimitiveSet(triangles);
            return patch;
        }

        /// A state set binding a sheet of `file` on the first unit: four grey texels, which the
        /// upload takes.
        osg::ref_ptr<osg::StateSet> binding(
            const std::string& file, std::uint32_t flags = osg::StateAttribute::ON, const std::uint8_t solidest = 128)
        {
            osg::ref_ptr<osg::Image> image = Testing::makeImage("", 2, 2);
            for (std::int32_t at = 0; at < 16; ++at)
                image->data()[at] = 128;
            image->data()[3] = solidest;
            image->setFileName(file);

            osg::ref_ptr<osg::StateSet> state = new osg::StateSet;
            state->setTextureAttributeAndModes(0, new osg::Texture2D(image), flags);
            return state;
        }

        /// The holds a read took, given back however the test ends, since a hold left standing aborts
        /// the binary.
        struct Given
        {
            SceneDesc& mScene;
            std::vector<ReadingHold>& mHolds;

            Given(SceneDesc& scene, std::vector<ReadingHold>& holds)
                : mScene(scene)
                , mHolds(holds)
            {
            }

            ~Given()
            {
                for (ReadingHold& hold : mHolds)
                    mScene.drop(std::move(hold));
            }
            Given(const Given&) = delete;
            Given& operator=(const Given&) = delete;
        };

        /// **A patch is read where the graph places it and wears the sheet its path binds**, as the
        /// cloud shell and the atmosphere read theirs. The dome hangs under a quarter turn about
        /// `x`, so a patch modelled toward `y` stands overhead. Its sheet is bound two nodes above
        /// it; read off the drawable and its parent alone, the patch had none and was left out.
        /// And a second patch, under a parent that binds its sheet `OVERRIDE`, wears that sheet
        /// over its own, as the rasterizer's state stack resolves the two.
        TEST(RtxNightSkyTest, aPatchStandsWhereTheGraphPlacesItAndWearsTheSheetItsPathBinds)
        {
            SceneIdentities identities;
            const osg::Matrix turn = osg::Matrix::rotate(osg::PI_2, osg::X_AXIS);
            osg::ref_ptr<osg::MatrixTransform> dome = new osg::MatrixTransform(turn);

            osg::ref_ptr<osg::Group> painted = new osg::Group;
            painted->setStateSet(binding("textures/nebula.dds"));
            osg::ref_ptr<osg::Group> between = new osg::Group;
            between->addChild(patchAround(osg::Vec3f(0.0f, 1.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f)));
            painted->addChild(between);
            dome->addChild(painted);

            osg::ref_ptr<osg::Group> locked = new osg::Group;
            locked->setStateSet(
                binding("textures/warrior.dds", osg::StateAttribute::ON | osg::StateAttribute::OVERRIDE));
            osg::ref_ptr<osg::Geometry> own = patchAround(osg::Vec3f(1.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f));
            own->setStateSet(binding("textures/thief.dds"));
            locked->addChild(own);
            dome->addChild(locked);

            SceneDesc scene(identities);
            ThreadContent thread;
            std::vector<ReadingHold> holds;

            const Given given{ scene, holds };

            const NightSky sky = readNightSky(scene, *dome, thread, holds);

            const NightSky::Patch& overhead = sky.mPatches[0];
            ASSERT_NE(overhead.mTexture, sNoRow) << "the sheet two nodes up was not found";
            EXPECT_EQ(pathOf(scene.textures().getRows()[overhead.mTexture]), "textures/nebula.dds");

            const osg::Vec3f placed = osg::Vec3f(0.0f, 1.0f, 0.0f) * turn;
            EXPECT_GT(placed.z(), 0.999f) << "the turn this test means stands the patch overhead";
            EXPECT_NEAR(overhead.mDirection.x(), placed.x(), 1e-5f);
            EXPECT_NEAR(overhead.mDirection.y(), placed.y(), 1e-5f);
            EXPECT_NEAR(overhead.mDirection.z(), placed.z(), 1e-5f)
                << "read where it was modelled and not where it stands";

            // A corner is `atan(0.05 * sqrt 2)` off the middle, whatever turn the dome stands under.
            EXPECT_NEAR(overhead.mAngularRadius, std::atan(0.05f * std::sqrt(2.0f)), 1e-5f);

            const NightSky::Patch& overridden = sky.mPatches[1];
            ASSERT_NE(overridden.mTexture, sNoRow);
            EXPECT_EQ(pathOf(scene.textures().getRows()[overridden.mTexture]), "textures/warrior.dds")
                << "the parent's OVERRIDE gave way to the drawable's own";
        }

        /// **A sheet lies on the sky as the mesh's coordinates lay it, whatever turn the sphere stands at**
        /// (GitHub #118, where each was laid by the angle to its furthest corner, upright). Every vertex's
        /// direction lands on that vertex's own coordinate, in both planes a sheet may be straight in: one of
        /// Bloodmoon's warrior, whose tile spans 0.8 radians of azimuth by 0.5 of elevation and repeats past
        /// one, laid across the seam at a half turn; and one of the mage, straight about the zenith and turned.
        /// A constellation reaches solid and shines as the stars do; a wash does not.
        TEST(RtxNightSkyTest, aSheetLiesWhereTheMeshsCoordinatesLayIt)
        {
            struct Corner
            {
                osg::Vec3f mTowards;
                osg::Vec2f mUv;
            };
            const auto towards = [](const float azimuth, const float elevation) {
                return osg::Vec3f(std::cos(elevation) * std::cos(azimuth), std::cos(elevation) * std::sin(azimuth),
                    std::sin(elevation));
            };

            std::vector<Corner> horizon;
            for (const float across : { -0.6f, 0.0f, 0.6f })
                for (const float elevation : { 0.4f, 0.75f, 1.1f })
                    horizon.push_back(Corner{ .mTowards = towards(osg::PIf + across, elevation),
                        .mUv = osg::Vec2f(0.5f + across / 0.8f, 0.5f - (elevation - 0.75f) / 0.5f) });

            // A square about the zenith, its `u` along a bearing of 0.7: the corner at `(x, y)` stands `|(x, y)|`
            // down from overhead. Its coordinates run 1.27 tiles either way, short of a field's.
            std::vector<Corner> overhead;
            for (const float x : { -0.3f, 0.0f, 0.3f })
                for (const float y : { -0.3f, 0.0f, 0.3f })
                    overhead.push_back(Corner{ .mTowards = towards(std::atan2(y, x), osg::PI_2f - std::hypot(x, y)),
                        .mUv = osg::Vec2f(0.4f + (x * std::cos(0.7f) + y * std::sin(0.7f)) * 1.5f,
                            0.6f + (y * std::cos(0.7f) - x * std::sin(0.7f)) * 1.5f) });

            const auto lay = [](const std::vector<Corner>& corners, const std::string& file, std::uint8_t solidest) {
                osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
                osg::ref_ptr<osg::Vec2Array> coords = new osg::Vec2Array;
                for (const Corner& corner : corners)
                {
                    vertices->push_back(corner.mTowards * 1000.0f);
                    coords->push_back(corner.mUv);
                }
                osg::ref_ptr<osg::DrawElementsUShort> triangles = new osg::DrawElementsUShort(GL_TRIANGLES);
                for (const std::int32_t cell : { 0, 1, 3, 4 })
                    for (const std::int32_t corner : { 0, 1, 4, 0, 4, 3 })
                        triangles->push_back(static_cast<std::uint16_t>(cell + corner));

                osg::ref_ptr<osg::Geometry> sheet = new osg::Geometry;
                sheet->setVertexArray(vertices);
                sheet->setTexCoordArray(0, coords, osg::Array::BIND_PER_VERTEX);
                sheet->addPrimitiveSet(triangles);
                sheet->setStateSet(binding(file, osg::StateAttribute::ON, solidest));
                return sheet;
            };

            osg::ref_ptr<osg::Group> dome = new osg::Group;
            dome->addChild(lay(horizon, "textures/warrior.dds", 255));
            dome->addChild(lay(overhead, "textures/nebula.dds", 128));

            SceneIdentities identities;
            SceneDesc scene(identities);
            ThreadContent thread;
            std::vector<ReadingHold> holds;
            const Given given{ scene, holds };

            SkyContent content;
            content.mNight = readNightSky(scene, *dome, thread, holds);

            for (const float turn : { 0.0f, 1.0f, -2.5f })
            {
                SCOPED_TRACE(turn);
                std::array<Shaders::SkyPatch, Shaders::SKY_PATCH_COUNT> patches{};
                describePatches(turn, content, patches);
                EXPECT_EQ(patches[0].mOverhead, 0u);
                EXPECT_EQ(patches[1].mOverhead, 1u);
                EXPECT_EQ(patches[0].mRadiance, Shaders::STAR_RADIANCE) << "a sheet that reaches solid";
                EXPECT_EQ(patches[1].mRadiance, Shaders::NEBULA_RADIANCE) << "a sheet that never does";

                const osg::Matrixf turned = osg::Matrixf::rotate(turn, osg::Z_AXIS);
                for (std::size_t patch = 0; patch < 2; ++patch)
                    for (const Corner& corner : patch == 0 ? horizon : overhead)
                    {
                        const osg::Vec3f ray = corner.mTowards * turned;
                        const float elevation = std::asin(std::min(ray.z(), 1.0f));
                        const float azimuth = std::atan2(ray.y(), ray.x());
                        const osg::Vec2f bearing(std::cos(azimuth), std::sin(azimuth));
                        const osg::Vec2f at = Shaders::skyPatchAt(
                            patches[patch], bearing * (osg::PI_2f - elevation), azimuth, elevation);

                        // An arc sine this near one is good to the root of a float's rounding.
                        EXPECT_NEAR(at.x(), corner.mUv.x(), 1.5e-3f) << "patch " << patch;
                        EXPECT_NEAR(at.y(), corner.mUv.y(), 1.5e-3f) << "patch " << patch;
                        EXPECT_GE(ray * patches[patch].mDirection, patches[patch].mCosine - 1.0e-6f);
                    }
            }
        }

        /// A patch adds to the sky's mean by the share of the hemisphere its triangles cover: one with its corners on
        /// the three axes is an eighth of the sphere, a quarter of the hemisphere. One corner is the zenith, which
        /// has no azimuth, so the sheet is laid about it.
        TEST(RtxNightSkyTest, aPatchAddsToTheSkysMeanByTheSkyItCovers)
        {
            osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
            vertices->push_back(osg::Vec3f(1000.0f, 0.0f, 0.0f));
            vertices->push_back(osg::Vec3f(0.0f, 1000.0f, 0.0f));
            vertices->push_back(osg::Vec3f(0.0f, 0.0f, 1000.0f));
            osg::ref_ptr<osg::Vec2Array> coords = new osg::Vec2Array;
            coords->push_back(osg::Vec2f(1.0f, 0.0f));
            coords->push_back(osg::Vec2f(0.0f, 1.0f));
            coords->push_back(osg::Vec2f(0.0f, 0.0f));

            const osg::ref_ptr<osg::StateSet> worn = binding("textures/nebula.dds");
            osg::ref_ptr<osg::Geometry> octant = new osg::Geometry;
            octant->setVertexArray(vertices);
            octant->setTexCoordArray(0, coords, osg::Array::BIND_PER_VERTEX);
            octant->addPrimitiveSet(new osg::DrawArrays(GL_TRIANGLES, 0, 3));
            octant->setStateSet(worn);

            SceneIdentities identities;
            SceneDesc scene(identities);
            ThreadContent thread;
            std::vector<ReadingHold> holds;
            const Given given{ scene, holds };

            const NightSky sky = readNightSky(scene, *octant, thread, holds);
            ASSERT_NE(sky.mPatches[0].mTexture, sNoRow);
            EXPECT_TRUE(sky.mPatches[0].mOverhead);

            const auto* texture
                = dynamic_cast<const osg::Texture2D*>(worn->getTextureAttribute(0, osg::StateAttribute::TEXTURE));
            ASSERT_NE(texture, nullptr);
            const osg::Vec3f mean = thread.factsOf(*texture->getImage()).mMean.mColour;
            ASSERT_GT(mean.x(), 0.0f);
            EXPECT_NEAR(sky.mGlow.x() / (mean.x() * Shaders::NEBULA_RADIANCE), 0.25f, 1.0e-5f);
        }

        /// **A field's tile is a whole number of them around the sky**, or its `u` jumps where the
        /// azimuth wraps. A band unwrapped at 1.3 tiles a radian measures `2π · 1.3 = 8.168` tiles
        /// around, which no seamless dome holds: the field is laid at eight, `π / 4` a tile. Sixteen
        /// columns from a tenth of a radian up to 1.4, so the sheet spans 10.6 tiles across and 1.69
        /// up, both over the span that makes it a field.
        TEST(RtxNightSkyTest, aFieldsTileIsAWholeNumberOfThemAroundTheSky)
        {
            SceneIdentities identities;
            constexpr float rate = 1.3f;
            constexpr std::int32_t columns = 16;
            osg::ref_ptr<osg::Vec3Array> vertices = new osg::Vec3Array;
            osg::ref_ptr<osg::Vec2Array> coords = new osg::Vec2Array;
            for (std::int32_t column = 0; column <= columns; ++column)
                for (const float elevation : { 0.1f, 1.4f })
                {
                    const float azimuth = 2.0f * osg::PIf * static_cast<float>(column) / columns;
                    vertices->push_back(osg::Vec3f(std::cos(elevation) * std::cos(azimuth),
                                            std::cos(elevation) * std::sin(azimuth), std::sin(elevation))
                        * 1000.0f);
                    coords->push_back(osg::Vec2f(azimuth, osg::PI_2f - elevation) * rate);
                }

            osg::ref_ptr<osg::Geometry> band = new osg::Geometry;
            band->setVertexArray(vertices);
            band->setTexCoordArray(0, coords, osg::Array::BIND_PER_VERTEX);
            osg::ref_ptr<osg::DrawElementsUShort> triangles = new osg::DrawElementsUShort(GL_TRIANGLES);
            for (std::int32_t column = 0; column < columns; ++column)
                for (const std::int32_t corner : { 0, 2, 3, 0, 3, 1 })
                    triangles->push_back(static_cast<std::uint16_t>(2 * column + corner));
            band->addPrimitiveSet(triangles);
            band->setStateSet(binding("textures/stars.dds"));

            osg::ref_ptr<osg::Group> dome = new osg::Group;
            dome->addChild(band);

            SceneDesc scene(identities);
            ThreadContent thread;
            std::vector<ReadingHold> holds;
            const Given given{ scene, holds };

            const NightSky sky = readNightSky(scene, *dome, thread, holds);
            ASSERT_NE(sky.mField, sNoRow) << "the band was not read as a field";
            EXPECT_FLOAT_EQ(sky.mTile, osg::PIf / 4.0f);
        }
    }
}
