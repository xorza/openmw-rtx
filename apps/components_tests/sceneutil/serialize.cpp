#include <sstream>

#include <gtest/gtest.h>

#include <osg/Group>
#include <osg/Matrixd>
#include <osg/StateSet>
#include <osg/Vec3d>
#include <osg/ref_ptr>
#include <osgDB/Options>
#include <osgDB/ReaderWriter>
#include <osgDB/Registry>

#include <components/sceneutil/material.hpp>
#include <components/sceneutil/positionattitudetransform.hpp>
#include <components/sceneutil/serialize.hpp>

namespace
{
    /// **A material's four colours survive the scene format both ways**: written by the serializers the tree registers
    /// and read back, each the colour it was and none another's.
    TEST(SceneUtilSerializeTest, aMaterialsColoursRoundTripEachToItself)
    {
        SceneUtil::registerSerializers();
        const osgDB::ReaderWriter* format = osgDB::Registry::instance()->getReaderWriterForExtension("osgt");
        ASSERT_NE(format, nullptr);
        osg::ref_ptr<osgDB::Options> options = new osgDB::Options;
        options->setPluginStringData("fileType", "Ascii");

        const osg::Vec4f ambient(0.125f, 0.25f, 0.375f, 0.5f);
        const osg::Vec4f diffuse(0.5f, 0.625f, 0.75f, 0.875f);
        const osg::Vec4f specular(1.0f, 0.875f, 0.75f, 0.625f);
        const osg::Vec4f emission(0.0625f, 0.1875f, 0.3125f, 0.4375f);
        osg::ref_ptr<SceneUtil::Material> material = new SceneUtil::Material;
        material->setAmbient(ambient);
        material->setDiffuse(diffuse);
        material->setSpecular(specular);
        material->setEmission(emission);
        osg::ref_ptr<osg::Group> node = new osg::Group;
        node->getOrCreateStateSet()->setAttribute(material);

        std::stringstream stream;
        ASSERT_TRUE(format->writeNode(*node, stream, options).success());
        osgDB::ReaderWriter::ReadResult read = format->readNode(stream, options);
        ASSERT_TRUE(read.validNode());
        const osg::StateSet* state = read.getNode()->getStateSet();
        ASSERT_NE(state, nullptr);
        const auto* back = dynamic_cast<const SceneUtil::Material*>(state->getAttribute(osg::StateAttribute::MATERIAL));
        ASSERT_NE(back, nullptr);

        EXPECT_EQ(back->getAmbient(), ambient);
        EXPECT_EQ(back->getDiffuse(), diffuse);
        EXPECT_EQ(back->getSpecular(), specular);
        EXPECT_EQ(back->getEmission(), emission);
    }

    /// **A node stands at a place no float holds, its matrices carry the place whole, and the scene format keeps
    /// it**: -966,934.37109375 is a 256th short of a float, which steps by a sixteenth there. Written as bytes,
    /// since the format's text keeps six digits of any number.
    TEST(SceneUtilSerializeTest, aNodesPositionIsAPlaceInDoublesInItsMatricesAndInTheSceneFormat)
    {
        const osg::Vec3d place(-966934.37109375, 94475.69140625, 8477.25);
        ASSERT_NE(static_cast<double>(static_cast<float>(place.x())), place.x());

        osg::ref_ptr<SceneUtil::PositionAttitudeTransform> node = new SceneUtil::PositionAttitudeTransform;
        node->setPosition(place);
        EXPECT_EQ(node->getPosition(), place);

        osg::Matrixd toWorld;
        ASSERT_TRUE(node->computeLocalToWorldMatrix(toWorld, nullptr));
        EXPECT_EQ(toWorld.getTrans(), place);
        osg::Matrixd toLocal;
        ASSERT_TRUE(node->computeWorldToLocalMatrix(toLocal, nullptr));
        EXPECT_EQ(toLocal.getTrans(), -place);

        SceneUtil::registerSerializers();
        const osgDB::ReaderWriter* format = osgDB::Registry::instance()->getReaderWriterForExtension("osgb");
        ASSERT_NE(format, nullptr);
        std::stringstream stream;
        ASSERT_TRUE(format->writeNode(*node, stream, nullptr).success());
        osgDB::ReaderWriter::ReadResult read = format->readNode(stream, nullptr);
        ASSERT_TRUE(read.validNode());
        const auto* back = dynamic_cast<const SceneUtil::PositionAttitudeTransform*>(read.getNode());
        ASSERT_NE(back, nullptr);
        EXPECT_EQ(back->getPosition(), place);
    }
}
