#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/MatrixTransform>
#include <osg/PrimitiveSet>
#include <osg/Vec2f>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/Vec4ub>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/graph.hpp>
#include <components/misc/osguservalues.hpp>
#include <components/misc/result.hpp>
#include <components/resource/entrybytes.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/mirror/reading/extractionstats.hpp>
#include <components/rtx/mirror/reading/meshreader.hpp>
#include <components/rtx/mirror/reading/mirrorpass.hpp>
#include <components/rtx/mirror/reading/modelderivation.hpp>
#include <components/rtx/mirror/reading/modelfold.hpp>
#include <components/rtx/mirror/reading/nodekind.hpp>
#include <components/rtx/mirror/reading/released.hpp>
#include <components/rtx/mirror/walk/meshresolver.hpp>
#include <components/rtx/preprocess/contentpreprocessor.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/packedstreams.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/uvdensity.hpp>
#include <components/shader/automaps.hpp>

namespace Rtx::Testing
{
    namespace
    {
        /// A resolver on a scene of its own, inside a pass, which is what `MirrorPass::getStats`
        /// insists on.
        struct Resolving
        {
            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities };
            ExtractionStats mStats;
            MirrorPass mPass;
            ContentPreprocessor mContent;
            MeshResolver mResolver{ mScene, mPass, mContent };

            Resolving() { mPass.mStats = &mStats; }
        };

        /// **A vertex the split added carries everything its source did, and its own normal.** A
        /// cube whose eight normals the export averaged over its right angles reads as twenty-four
        /// vertices — `CreaseSplit` says why — and every corner of every triangle still names the
        /// position and the coordinates the file gave it, with its own face's normal.
        TEST(RtxMeshReaderTest, aVertexTheSplitAddedCarriesItsSourcesAttributesAndItsOwnNormal)
        {
            const std::array<std::uint32_t, 36> named{ 0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1,
                6, 5, 2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7 };

            osg::ref_ptr<osg::Vec3Array> positions = new osg::Vec3Array;
            osg::ref_ptr<osg::Vec3Array> normals = new osg::Vec3Array;
            osg::ref_ptr<osg::Vec2Array> texCoords = new osg::Vec2Array;
            for (std::uint32_t vertex = 0; vertex < 8; ++vertex)
            {
                const float x = (vertex == 1 || vertex == 2 || vertex == 5 || vertex == 6) ? 1.0f : 0.0f;
                const float y = (vertex == 2 || vertex == 3 || vertex == 6 || vertex == 7) ? 1.0f : 0.0f;
                const float z = vertex >= 4 ? 1.0f : 0.0f;
                positions->push_back(osg::Vec3f(x, y, z));
                osg::Vec3f normal(x * 2.0f - 1.0f, y * 2.0f - 1.0f, z * 2.0f - 1.0f);
                normal.normalize();
                normals->push_back(normal);
                texCoords->push_back(osg::Vec2f(static_cast<float>(vertex), 0.5f));
            }

            osg::ref_ptr<osg::Geometry> cube = new osg::Geometry;
            cube->setVertexArray(positions);
            cube->setNormalArray(normals, osg::Array::BIND_PER_VERTEX);
            cube->setTexCoordArray(0, texCoords, osg::Array::BIND_PER_VERTEX);
            cube->addPrimitiveSet(new osg::DrawElementsUInt(GL_TRIANGLES, named.begin(), named.end()));

            ContentPreprocessor content;
            MeshReader reader;
            MeshReading reading;
            ASSERT_EQ(reader.read(content, readDrawable(*cube, NodeKinds{}.of(*cube), {}), nullptr, reading).value(),
                MeshRead::Triangles);

            const MeshArrays& arrays = reading.mArrays;
            ASSERT_EQ(arrays.mPositions.size(), 24u);
            ASSERT_EQ(arrays.mNormals.size(), 24u);
            ASSERT_EQ(arrays.mTexCoords.size(), 24u);
            ASSERT_EQ(arrays.mIndices.size(), 36u);

            for (std::size_t t = 0; t < 12; ++t)
            {
                const osg::Vec3f& a = (*positions)[named[3 * t]];
                osg::Vec3f face = ((*positions)[named[3 * t + 1]] - a) ^ ((*positions)[named[3 * t + 2]] - a);
                face.normalize();
                for (std::size_t corner = 0; corner < 3; ++corner)
                {
                    const std::uint32_t read = arrays.mIndices[3 * t + corner];
                    const std::uint32_t written = named[3 * t + corner];
                    EXPECT_EQ(arrays.mPositions[read], (*positions)[written])
                        << "triangle " << t << ", corner " << corner;
                    EXPECT_EQ(arrays.mTexCoords[read], (*texCoords)[written])
                        << "triangle " << t << ", corner " << corner;
                    EXPECT_LT((arrays.mNormals[read] - face).length(), 1e-6f)
                        << "triangle " << t << ", corner " << corner;
                }
            }
        }

        /// **A drawable is split across the other shapes of its model that stand where it stands.** A floor quad
        /// whose corners along y = 1 lean toward a wall, as Morrowind's exporter averaged them across the right
        /// angle, beside the wall as a shape of its own: read in a model the loader marked, the floor's corners take
        /// its own normal; read alone, or beside a wall a transform stands elsewhere (the same positions in another
        /// space) or a callback moves, they keep the lean.
        TEST(RtxMeshReaderTest, aDrawableIsSplitAcrossTheShapesItsModelStandsBesideIt)
        {
            const osg::Vec3f averaged = osg::Vec3f(0.0f, -1.0f, 1.0f) / std::numbers::sqrt2_v<float>;
            const osg::Vec3f up(0.0f, 0.0f, 1.0f);
            const osg::Vec3f wallNormal(0.0f, -1.0f, 0.0f);

            osg::ref_ptr<osg::Geometry> floor = makeQuad();
            floor->setNormalArray(makePositions({ up, up, averaged, averaged }), osg::Array::BIND_PER_VERTEX);

            const auto makeWall = [&] {
                osg::ref_ptr<osg::Geometry> wall = new osg::Geometry;
                wall->setVertexArray(makePositions({ osg::Vec3f(0.0f, 1.0f, 0.0f), osg::Vec3f(1.0f, 1.0f, 0.0f),
                    osg::Vec3f(1.0f, 1.0f, 1.0f), osg::Vec3f(0.0f, 1.0f, 1.0f) }));
                wall->setNormalArray(
                    makePositions({ averaged, averaged, wallNormal, wallNormal }), osg::Array::BIND_PER_VERTEX);
                wall->addPrimitiveSet(makeTriangles({ 0, 1, 2, 0, 2, 3 }));
                return wall;
            };

            const auto modelWith = [&](const osg::ref_ptr<osg::Node>& beside) {
                osg::ref_ptr<osg::Group> model = new osg::Group;
                model->setUserValue(Misc::OsgUserValues::sFilePath, std::string("meshes/model.nif"));
                model->addChild(floor);
                model->addChild(beside);
                return model;
            };

            const auto normalsIn = [&](const osg::Node* model) {
                ContentPreprocessor content;
                MeshReader reader;
                MeshReading reading;
                EXPECT_EQ(
                    reader.read(content, readDrawable(*floor, NodeKinds{}.of(*floor), {}), model, reading).value(),
                    MeshRead::Triangles);
                return std::vector<osg::Vec3f>(reading.mArrays.mNormals.begin(), reading.mArrays.mNormals.end());
            };

            const std::vector<osg::Vec3f> written{ up, up, averaged, averaged };

            const std::vector<osg::Vec3f> beside = normalsIn(modelWith(makeWall()));
            ASSERT_EQ(beside.size(), 4u);
            for (const std::size_t corner : { 2u, 3u })
                EXPECT_LT((beside[corner] - up).length(), 1e-6f) << "corner " << corner;
            EXPECT_EQ(beside[0], up);
            EXPECT_EQ(beside[1], up);

            EXPECT_EQ(normalsIn(nullptr), written) << "read alone";

            osg::ref_ptr<osg::MatrixTransform> elsewhere = new osg::MatrixTransform(osg::Matrix::translate(0, 0, 10));
            elsewhere->addChild(makeWall());
            EXPECT_EQ(normalsIn(modelWith(elsewhere)), written) << "beside a wall standing elsewhere";

            osg::ref_ptr<osg::MatrixTransform> moved = new osg::MatrixTransform;
            moved->addUpdateCallback(new osg::NodeCallback);
            moved->addChild(makeWall());
            EXPECT_EQ(normalsIn(modelWith(moved)), written) << "beside a wall a callback moves";

            // **One reader across a model's drawables answers as a reader each**, though it reads
            // each shape of the model once (`MeshReader::facesOf`), and sees a shape the model
            // gained since: the floor read in a model of its own, the wall added to that model, and
            // the floor read again, then the wall beside it and the floor in another model.
            ContentPreprocessor content;
            MeshReader reader;
            const auto normalsOf = [&](osg::Geometry& shape, const osg::Node& model) {
                MeshReading reading;
                EXPECT_EQ(reader.read(content, readDrawable(shape, NodeKinds{}.of(shape), {}), &model, reading).value(),
                    MeshRead::Triangles);
                return std::vector<osg::Vec3f>(reading.mArrays.mNormals.begin(), reading.mArrays.mNormals.end());
            };
            const osg::ref_ptr<osg::Group> growing = new osg::Group;
            growing->setUserValue(Misc::OsgUserValues::sFilePath, std::string("meshes/model.nif"));
            growing->addChild(floor);
            EXPECT_EQ(normalsOf(*floor, *growing), written) << "a model of the floor alone";

            const osg::ref_ptr<osg::Geometry> wall = makeWall();
            growing->addChild(wall);
            EXPECT_EQ(normalsOf(*floor, *growing), beside) << "the wall the model gained";

            const osg::ref_ptr<osg::Group> fresh = modelWith(makeWall());
            const auto wallIn = [&](const osg::Node& model) {
                ContentPreprocessor own;
                MeshReader alone;
                MeshReading reading;
                EXPECT_EQ(alone.read(own, readDrawable(*wall, NodeKinds{}.of(*wall), {}), &model, reading).value(),
                    MeshRead::Triangles);
                return std::vector<osg::Vec3f>(reading.mArrays.mNormals.begin(), reading.mArrays.mNormals.end());
            };
            EXPECT_EQ(normalsOf(*wall, *growing), wallIn(*growing)) << "the wall, read after the floor";
            EXPECT_EQ(normalsOf(*floor, *fresh), beside) << "the floor in another model";

            // **And the model last read beside, with the shape its faces were read off, goes to the sink at the
            // sweep**, where the next model's read let go of both in place, on the frame's thread; the read after it
            // finds the faces again from nothing.
            const osg::Node* const freshWall = fresh->getChild(1);
            EXPECT_EQ(fresh->referenceCount(), 2) << "the test's and the reader's";
            EXPECT_EQ(freshWall->referenceCount(), 2) << "its model's and the reader's";
            Released released;
            reader.letGoOfModel(released);
            EXPECT_EQ(released.get().size(), 2u) << "the model and its wall";
            EXPECT_EQ(fresh->referenceCount(), 2) << "the test's and the sink's";
            released.clear();
            EXPECT_EQ(fresh->referenceCount(), 1);
            EXPECT_EQ(freshWall->referenceCount(), 1);
            reader.letGoOfModel(released);
            EXPECT_TRUE(released.isEmpty()) << "a reader that holds no model let go of one";
            EXPECT_EQ(normalsOf(*floor, *fresh), beside) << "read again after the sweep";
        }

        /// **A model's derivation keeps each geometry's fold on it, and a read that keys alike takes it**: the floor
        /// beside the wall in a marked model, derived, carries its split normals, 2 of its corners turned up, which a
        /// read of the floor in that model takes without asking a shape; and the model's bytes count them, three
        /// floats a split normal and four bytes a kept corner and a copy. Beside a wall a callback moves, as a clone's
        /// animated part stands, the read keys otherwise and folds the floor itself, keeping the lean.
        TEST(RtxMeshReaderTest, aModelsDerivationKeepsEachFoldAndAReadThatKeysAlikeTakesIt)
        {
            const osg::Vec3f averaged = osg::Vec3f(0.0f, -1.0f, 1.0f) / std::numbers::sqrt2_v<float>;
            const osg::Vec3f up(0.0f, 0.0f, 1.0f);
            const osg::Vec3f wallNormal(0.0f, -1.0f, 0.0f);
            const auto makeFloor = [&] {
                osg::ref_ptr<osg::Geometry> floor = makeQuad();
                floor->setNormalArray(makePositions({ up, up, averaged, averaged }), osg::Array::BIND_PER_VERTEX);
                return floor;
            };
            const auto makeWall = [&] {
                osg::ref_ptr<osg::Geometry> wall = new osg::Geometry;
                wall->setVertexArray(makePositions({ osg::Vec3f(0.0f, 1.0f, 0.0f), osg::Vec3f(1.0f, 1.0f, 0.0f),
                    osg::Vec3f(1.0f, 1.0f, 1.0f), osg::Vec3f(0.0f, 1.0f, 1.0f) }));
                wall->setNormalArray(
                    makePositions({ averaged, averaged, wallNormal, wallNormal }), osg::Array::BIND_PER_VERTEX);
                wall->addPrimitiveSet(makeTriangles({ 0, 1, 2, 0, 2, 3 }));
                return wall;
            };

            const osg::ref_ptr<osg::Geometry> floor = makeFloor();
            osg::ref_ptr<osg::Group> model = new osg::Group;
            model->setUserValue(Misc::OsgUserValues::sFilePath, std::string("meshes/model.nif"));
            model->addChild(floor);
            model->addChild(makeWall());
            const std::uint64_t unfolded = Resource::templateBytes(*model).mHeld;

            ModelDerivation derivation(nullptr, 1);
            derivation.derive(*model);
            const ModelFold* const fold = ModelFold::of(*floor);
            ASSERT_NE(fold, nullptr);
            ASSERT_EQ(fold->mNormals.size(), 4u);
            EXPECT_LT((fold->mNormals[2] - up).length(), 1e-6f);
            EXPECT_LT((fold->mNormals[3] - up).length(), 1e-6f);
            EXPECT_EQ(fold->mKept, (std::vector<std::uint32_t>{ 0, 1, 2, 0, 2, 3 }));
            EXPECT_TRUE(fold->mSources.empty()) << "no vertex added";
            EXPECT_EQ(Resource::templateBytes(*model).mHeld - unfolded, 6u * 4u + 4u * 12u + 4u * 6u + 4u * 12u)
                << "both shapes' kept corners and split normals";

            const auto read = [&](const osg::Node& in, std::uint32_t& asked) {
                ContentPreprocessor content;
                MeshReader reader;
                MeshReading reading;
                EXPECT_EQ(reader.read(content, readDrawable(*floor, NodeKinds{}.of(*floor), {}), &in, reading).value(),
                    MeshRead::Triangles);
                asked = content.takeStats().at(ContentPassId::Shape).mAsked;
                return std::vector<osg::Vec3f>(reading.mArrays.mNormals.begin(), reading.mArrays.mNormals.end());
            };
            std::uint32_t asked = 0;
            EXPECT_EQ(read(*model, asked), fold->mNormals);
            EXPECT_EQ(asked, 0u) << "a shape asked where the floor carried its fold";

            osg::ref_ptr<osg::Group> clone = new osg::Group;
            clone->setUserValue(Misc::OsgUserValues::sFilePath, std::string("meshes/model.nif"));
            clone->addChild(floor);
            osg::ref_ptr<osg::MatrixTransform> moved = new osg::MatrixTransform;
            moved->addUpdateCallback(new osg::NodeCallback);
            moved->addChild(makeWall());
            clone->addChild(moved);
            EXPECT_EQ(read(*clone, asked), (std::vector<osg::Vec3f>{ up, up, averaged, averaged }));
            EXPECT_EQ(asked, 1u) << "the fold kept for another beside taken";
        }

        /// **A drawable's model is the nearest node above it the loader marked as a file's**, and
        /// none where nothing above it is.
        TEST(RtxMeshReaderTest, aDrawablesModelIsTheNearestFileAboveIt)
        {
            osg::ref_ptr<osg::Group> outer = new osg::Group;
            outer->setUserValue(Misc::OsgUserValues::sFilePath, std::string("meshes/outer.nif"));
            osg::ref_ptr<osg::Group> model = new osg::Group;
            model->setUserValue(Misc::OsgUserValues::sFilePath, std::string("meshes/model.nif"));
            osg::ref_ptr<osg::Group> between = new osg::Group;
            osg::ref_ptr<osg::Geometry> quad = makeQuad();

            const std::array<osg::Node*, 4> path{ outer.get(), model.get(), between.get(), quad.get() };
            EXPECT_EQ(modelOf(path), model.get());
            EXPECT_EQ(modelOf(std::span(path).subspan(2)), nullptr);
            EXPECT_EQ(modelOf({}), nullptr);
        }

        /// **A model is named by the file it was read from**, which the loader puts on its root, and by its root's
        /// name where it was read from none.
        TEST(RtxMeshReaderTest, aModelIsNamedByItsFileAndElseByItsRoot)
        {
            osg::ref_ptr<osg::Group> read = new osg::Group;
            read->setName("Scene Root");
            read->setUserValue(Misc::OsgUserValues::sFilePath, std::string("meshes/x/ex_hlaalu_b_01.nif"));
            EXPECT_EQ(modelNameOf(*read), "meshes/x/ex_hlaalu_b_01.nif");

            osg::ref_ptr<osg::Group> built = new osg::Group;
            built->setName("built in memory");
            EXPECT_EQ(modelNameOf(*built), "built in memory");
        }

        TEST(RtxMeshReaderTest, aReadingIsWhatTheGeometryHoldsFoldedAndAnOverallNormalIsSpread)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();

            quad->setNormalArray(makePositions({ osg::Vec3f(0.0f, 0.0f, 1.0f) }), osg::Array::BIND_OVERALL);

            ContentPreprocessor content;
            MeshReader reader;
            MeshReading reading;
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading).value(),
                MeshRead::Triangles);

            EXPECT_EQ(reading.mArrays.mPositions.size(), 4u);
            EXPECT_EQ(reading.mArrays.mIndices.size(), 6u) << "two triangles, none of them the other's reverse";
            EXPECT_FALSE(reading.mShape.mSheet);
            EXPECT_TRUE(reading.mArrays.mTexCoords.empty()) << "the quad carries none";
            EXPECT_TRUE(reading.mArrays.mColours.empty()) << "nor any colour";

            ASSERT_EQ(reading.mArrays.mNormals.size(), 4u)
                << "one normal for the whole drawable is a normal at every vertex";
            for (const osg::Vec3f& normal : reading.mArrays.mNormals)
                EXPECT_EQ(normal, osg::Vec3f(0.0f, 0.0f, 1.0f));

            // **Element nought, whatever the array's length**, as OpenGL reads an overall array: an
            // overall array as long as the vertices is not read per vertex.
            quad->setNormalArray(makePositions({ osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(0.0f, 1.0f, 0.0f),
                                     osg::Vec3f(0.0f, 1.0f, 0.0f), osg::Vec3f(0.0f, 1.0f, 0.0f) }),
                osg::Array::BIND_OVERALL);
            MeshReading asLong;
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, asLong).value(),
                MeshRead::Triangles);
            ASSERT_EQ(asLong.mArrays.mNormals.size(), 4u);
            for (const osg::Vec3f& normal : asLong.mArrays.mNormals)
                EXPECT_EQ(normal, osg::Vec3f(0.0f, 0.0f, 1.0f)) << "an overall array was read per vertex";

            // **A normal that is not a finite number is read as none**, per vertex and overall, and a
            // per-vertex array with none of them is read in place rather than copied.
            const float nan = std::numeric_limits<float>::quiet_NaN();
            const float inf = std::numeric_limits<float>::infinity();
            osg::ref_ptr<osg::Vec3Array> perVertex = makePositions({ osg::Vec3f(0.0f, 0.0f, 1.0f),
                osg::Vec3f(nan, 0.0f, 1.0f), osg::Vec3f(0.0f, -inf, 0.0f), osg::Vec3f(0.0f, 0.0f, 1.0f) });
            quad->setNormalArray(perVertex, osg::Array::BIND_PER_VERTEX);
            MeshReading unwritten;
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, unwritten).value(),
                MeshRead::Triangles);
            EXPECT_EQ(unwritten.mArrays.mNormals.size(), 4u);
            EXPECT_EQ(std::vector<osg::Vec3f>(unwritten.mArrays.mNormals.begin(), unwritten.mArrays.mNormals.end()),
                (std::vector<osg::Vec3f>{
                    osg::Vec3f(0.0f, 0.0f, 1.0f), osg::Vec3f(), osg::Vec3f(), osg::Vec3f(0.0f, 0.0f, 1.0f) }));

            (*perVertex)[1] = osg::Vec3f(0.0f, 0.0f, 1.0f);
            (*perVertex)[2] = osg::Vec3f(0.0f, 0.0f, 1.0f);
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, unwritten).value(),
                MeshRead::Triangles);
            EXPECT_EQ(unwritten.mArrays.mNormals.data(), perVertex->asVector().data()) << "a finite array was copied";

            quad->setNormalArray(makePositions({ osg::Vec3f(nan, nan, nan) }), osg::Array::BIND_OVERALL);
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, unwritten).value(),
                MeshRead::Triangles);
            ASSERT_EQ(unwritten.mArrays.mNormals.size(), 4u);
            for (const osg::Vec3f& normal : unwritten.mArrays.mNormals)
                EXPECT_EQ(normal, osg::Vec3f()) << "an overall normal that is not finite";

            // A drawable with no triangles mirrors nothing, and says so rather than reading zero.
            osg::ref_ptr<osg::Geometry> empty = new osg::Geometry;
            EXPECT_EQ(reader.read(content, readDrawable(*empty, NodeKinds{}.of(*empty), {}), nullptr, reading).value(),
                MeshRead::Empty);

            // One whose triangles name a vertex it does not have is refused by name: four vertices,
            // and the second triangle ends at index four.
            osg::ref_ptr<osg::Geometry> past = makeIndexPastItsVertices();
            const Result<MeshRead, std::string> refused
                = reader.read(content, readDrawable(*past, NodeKinds{}.of(*past), {}), nullptr, reading);
            ASSERT_FALSE(refused.isOk()) << "a triangle past its vertices was read";
            EXPECT_EQ(refused.error(), "its triangles name vertex 4 of 4");

            // And one with a vertex that is not a finite number, as a place that is not one stands
            // nothing: nothing stands in for where a vertex is.
            osg::ref_ptr<osg::Geometry> unplaced = makeQuad();
            (*static_cast<osg::Vec3Array*>(unplaced->getVertexArray()))[2].y() = std::numeric_limits<float>::infinity();
            const Result<MeshRead, std::string> notFinite
                = reader.read(content, readDrawable(*unplaced, NodeKinds{}.of(*unplaced), {}), nullptr, reading);
            ASSERT_FALSE(notFinite.isOk()) << "a vertex that is not finite was read";
            EXPECT_EQ(notFinite.error(), "its vertices are not finite numbers");
        }

        /// The colours are decoded on the way in, whichever of the two arrays the loader built.
        ///
        /// **The values are the sRGB curve's own**, worked out here rather than asked of
        /// `Rtx::toLinear`: a test that asked the decoder what the decoder answers would pass
        /// against any curve at all. `(k / 255 + 0.055) / 1.055` raised to 2.4, which for 64, 128
        /// and 255 is 0.05126946, 0.21586050 and 1.
        TEST(RtxMeshReaderTest, coloursAreDecodedToLightFromEitherArrayTheLoaderBuilds)
        {
            constexpr float sAt64 = 0.05126946f;
            constexpr float sAt128 = 0.21586050f;

            ContentPreprocessor content;
            MeshReader reader;
            MeshReading reading;

            // What `NifOsg` builds from a `NiGeometryData`: four floats a vertex.
            osg::ref_ptr<osg::Geometry> floats = makeQuad();
            osg::ref_ptr<osg::Vec4Array> asFloats = new osg::Vec4Array;
            for (std::int32_t at = 0; at < 4; ++at)
                asFloats->push_back(osg::Vec4f(64.0f / 255.0f, 128.0f / 255.0f, 1.0f, 1.0f));
            floats->setColorArray(asFloats, osg::Array::BIND_PER_VERTEX);

            ASSERT_EQ(
                reader.read(content, readDrawable(*floats, NodeKinds{}.of(*floats), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            ASSERT_EQ(reading.mArrays.mColours.size(), 4u);
            for (const osg::Vec3f& colour : reading.mArrays.mColours)
            {
                EXPECT_FLOAT_EQ(colour.x(), sAt64);
                EXPECT_FLOAT_EQ(colour.y(), sAt128);
                EXPECT_FLOAT_EQ(colour.z(), 1.0f) << "the byte the curve leaves alone";
            }

            // What a `BSTriShape` and `Terrain::Storage` build: one byte a channel.
            osg::ref_ptr<osg::Geometry> bytes = makeQuad();
            osg::ref_ptr<osg::Vec4ubArray> asBytes = new osg::Vec4ubArray;
            for (std::int32_t at = 0; at < 4; ++at)
                asBytes->push_back(osg::Vec4ub(64, 128, 255, 255));
            bytes->setColorArray(asBytes, osg::Array::BIND_PER_VERTEX);

            ASSERT_EQ(reader.read(content, readDrawable(*bytes, NodeKinds{}.of(*bytes), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            ASSERT_EQ(reading.mArrays.mColours.size(), 4u);
            for (const osg::Vec3f& colour : reading.mArrays.mColours)
            {
                EXPECT_FLOAT_EQ(colour.x(), sAt64) << "the two arrays decode to one answer";
                EXPECT_FLOAT_EQ(colour.y(), sAt128);
                EXPECT_FLOAT_EQ(colour.z(), 1.0f);
            }

            // One colour for the whole drawable is a colour at every vertex, as an overall normal
            // is a normal at every vertex.
            osg::ref_ptr<osg::Geometry> overall = makeQuad();
            osg::ref_ptr<osg::Vec4Array> one = new osg::Vec4Array;
            one->push_back(osg::Vec4f(1.0f, 128.0f / 255.0f, 0.0f, 1.0f));
            overall->setColorArray(one, osg::Array::BIND_OVERALL);

            ASSERT_EQ(
                reader.read(content, readDrawable(*overall, NodeKinds{}.of(*overall), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            ASSERT_EQ(reading.mArrays.mColours.size(), 4u);
            for (const osg::Vec3f& colour : reading.mArrays.mColours)
            {
                EXPECT_FLOAT_EQ(colour.x(), 1.0f);
                EXPECT_FLOAT_EQ(colour.y(), sAt128);
                EXPECT_FLOAT_EQ(colour.z(), 0.0f);
            }

            // **A colour that is not a finite number is read as white**, the table's "no tint", per
            // vertex and overall. Only the colour: an alpha that is not one is not read at all.
            const osg::Vec3f white(1.0f, 1.0f, 1.0f);
            (*asFloats)[1] = osg::Vec4f(std::numeric_limits<float>::quiet_NaN(), 0.5f, 0.5f, 1.0f);
            (*asFloats)[2] = osg::Vec4f(64.0f / 255.0f, std::numeric_limits<float>::infinity(), 1.0f, 1.0f);
            (*asFloats)[3].w() = std::numeric_limits<float>::quiet_NaN();
            ASSERT_EQ(
                reader.read(content, readDrawable(*floats, NodeKinds{}.of(*floats), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            ASSERT_EQ(reading.mArrays.mColours.size(), 4u);
            EXPECT_FLOAT_EQ(reading.mArrays.mColours[0].x(), sAt64);
            EXPECT_EQ(reading.mArrays.mColours[1], white);
            EXPECT_EQ(reading.mArrays.mColours[2], white);
            EXPECT_FLOAT_EQ(reading.mArrays.mColours[3].y(), sAt128) << "a colour whose alpha alone is not finite";

            (*one)[0] = osg::Vec4f(0.0f, std::numeric_limits<float>::quiet_NaN(), 0.0f, 1.0f);
            ASSERT_EQ(
                reader.read(content, readDrawable(*overall, NodeKinds{}.of(*overall), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            for (const osg::Vec3f& colour : reading.mArrays.mColours)
                EXPECT_EQ(colour, white) << "an overall colour that is not finite";
        }

        /// An array this cannot match to the vertices refuses the whole face, and says which: one of
        /// another length, or one of a type this does not read. Read against the wrong vertices, or
        /// left out, it would be a picture of something the content did not describe — a face lit
        /// by the wrong normals, or one drawn untextured.
        TEST(RtxMeshReaderTest, anArrayThatDoesNotMatchTheVerticesRefusesTheFaceAndSaysWhich)
        {
            const auto pairs = [](std::size_t count) {
                osg::ref_ptr<osg::Vec2Array> array = new osg::Vec2Array(static_cast<std::uint32_t>(count));
                return array;
            };

            osg::ref_ptr<osg::Geometry> shortNormals = makeQuad();
            shortNormals->setNormalArray(
                makePositions({ osg::Vec3f(0, 0, 1), osg::Vec3f(0, 0, 1), osg::Vec3f(0, 0, 1) }),
                osg::Array::BIND_PER_VERTEX);

            osg::ref_ptr<osg::Geometry> doubleNormals = makeQuad();
            doubleNormals->setNormalArray(new osg::Vec3dArray(4), osg::Array::BIND_PER_VERTEX);

            osg::ref_ptr<osg::Geometry> shortCoords = makeQuad();
            shortCoords->setTexCoordArray(0, pairs(2));

            osg::ref_ptr<osg::Geometry> tripleCoords = makeQuad();
            tripleCoords->setTexCoordArray(0, new osg::Vec3Array(4));

            osg::ref_ptr<osg::Geometry> shortSecond = makeQuad();
            shortSecond->setTexCoordArray(0, pairs(4));
            shortSecond->setTexCoordArray(1, pairs(3));

            osg::ref_ptr<osg::Vec4Array> two = new osg::Vec4Array(2);
            osg::ref_ptr<osg::Geometry> shortColours = makeQuad();
            shortColours->setColorArray(two, osg::Array::BIND_PER_VERTEX);

            osg::ref_ptr<osg::Geometry> tripleColours = makeQuad();
            tripleColours->setColorArray(new osg::Vec3Array(4), osg::Array::BIND_PER_VERTEX);

            osg::ref_ptr<osg::Geometry> shortTangents = makeQuad();
            shortTangents->setTexCoordArray(Shader::sTangentUnit, new osg::Vec4Array(3));

            osg::ref_ptr<osg::Geometry> tripleTangents = makeQuad();
            tripleTangents->setTexCoordArray(Shader::sTangentUnit, new osg::Vec3Array(4));

            const std::array<std::pair<osg::ref_ptr<osg::Geometry>, std::string_view>, 9> broken{ {
                { shortNormals, "it has 3 normals for 4 vertices" },
                { doubleNormals, "its normals are not three floats each" },
                { shortCoords, "it has 2 texture coordinates for 4 vertices" },
                { tripleCoords, "its texture coordinates are not two floats each" },
                { shortSecond, "it has 3 texture coordinates for 4 vertices" },
                { shortColours, "it has 2 colours for 4 vertices" },
                { tripleColours, "its colours are neither four floats nor four bytes each" },
                { shortTangents, "it has 3 tangents for 4 vertices" },
                { tripleTangents, "its tangents are not four floats each" },
            } };

            ContentPreprocessor content;
            MeshReader reader;
            MeshReading reading;
            for (const auto& [geometry, why] : broken)
            {
                const Result<MeshRead, std::string> refused
                    = reader.read(content, readDrawable(*geometry, NodeKinds{}.of(*geometry), {}), nullptr, reading);
                ASSERT_FALSE(refused.isOk()) << "read a face that should be refused because " << why;
                EXPECT_EQ(refused.error(), why);
            }

            // And the same quad with every array matching is read, so what refused each of those is
            // the array and not the quad.
            osg::ref_ptr<osg::Geometry> whole = makeQuad();
            whole->setNormalArray(new osg::Vec3Array(4), osg::Array::BIND_PER_VERTEX);
            whole->setTexCoordArray(0, pairs(4));
            whole->setTexCoordArray(1, pairs(4));
            whole->setColorArray(new osg::Vec4Array(4), osg::Array::BIND_PER_VERTEX);
            whole->setTexCoordArray(Shader::sTangentUnit, new osg::Vec4Array(4));
            EXPECT_EQ(reader.read(content, readDrawable(*whole, NodeKinds{}.of(*whole), {}), nullptr, reading).value(),
                MeshRead::Triangles);
        }

        /// The tangents `Shader::MapVisitor` builds are read as they are, and their unit is not
        /// taken for a second set: four floats a vertex there would otherwise refuse the face as
        /// coordinates of the wrong type. Unit one holds unit nought's coordinates and units two
        /// and three a second set, each in an array of its own, so units two and three read it.
        TEST(RtxMeshReaderTest, theTangentUnitIsReadAsTangentsAndNotAsASecondSet)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            osg::ref_ptr<osg::Vec2Array> first = new osg::Vec2Array(4);
            osg::ref_ptr<osg::Vec2Array> second = new osg::Vec2Array(4);
            (*first)[1] = osg::Vec2f(1.0f, 0.0f);
            (*second)[1] = osg::Vec2f(0.5f, 0.0f);

            // Unit one holds the first set in an array of its own, as `NifOsg` binds every unit:
            // the same coordinates, so the same set.
            quad->setTexCoordArray(0, first);
            quad->setTexCoordArray(1, new osg::Vec2Array(*first));
            quad->setTexCoordArray(2, second);
            quad->setTexCoordArray(3, new osg::Vec2Array(*second));

            ContentPreprocessor content;
            MeshReader reader;
            MeshReading reading;
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            EXPECT_TRUE(reading.mArrays.mTangents.empty()) << "a quad no normal map is read through";

            osg::ref_ptr<osg::Vec4Array> tangents = new osg::Vec4Array;
            tangents->push_back(osg::Vec4f(1.0f, 0.0f, 0.0f, 1.0f));
            tangents->push_back(osg::Vec4f(0.0f, 1.0f, 0.0f, -1.0f));
            tangents->push_back(osg::Vec4f(0.0f, 0.0f, 2.0f, 1.0f));
            tangents->push_back(osg::Vec4f());
            quad->setTexCoordArray(Shader::sTangentUnit, tangents, osg::Array::BIND_PER_VERTEX);

            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            ASSERT_EQ(reading.mArrays.mTangents.size(), 4u);
            for (std::size_t vertex = 0; vertex < 4; ++vertex)
                EXPECT_EQ(reading.mArrays.mTangents[vertex], (*tangents)[vertex]) << vertex;
            EXPECT_EQ(reading.mArrays.mTangents.data(), tangents->asVector().data()) << "a finite array was copied";

            // **A tangent that is not a finite number is read as none**, as a normal is: the
            // generator builds one from the normals the content wrote.
            const std::vector<osg::Vec4f> written = tangents->asVector();
            (*tangents)[1].x() = std::numeric_limits<float>::quiet_NaN();
            (*tangents)[2].w() = std::numeric_limits<float>::infinity();
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            EXPECT_EQ(std::vector<osg::Vec4f>(reading.mArrays.mTangents.begin(), reading.mArrays.mTangents.end()),
                (std::vector<osg::Vec4f>{ written[0], osg::Vec4f(), osg::Vec4f(), written[3] }));

            EXPECT_EQ(
                std::vector<osg::Vec2f>(reading.mArrays.mExtraTexCoords.begin(), reading.mArrays.mExtraTexCoords.end()),
                second->asVector())
                << "one set past the first, as it stands";
            // Two bits a unit: units two and three read the first set past the first.
            EXPECT_EQ(reading.mArrays.mUnitSets, (1u << 4) | (1u << 6));

            // **A coordinate that is not a finite number is read as none**, nought, in either set;
            // and a unit holding a copy of a set with one is still that set, as its bits are.
            (*first)[2] = osg::Vec2f(std::numeric_limits<float>::quiet_NaN(), 0.0f);
            (*second)[3] = osg::Vec2f(0.0f, std::numeric_limits<float>::infinity());
            quad->setTexCoordArray(1, new osg::Vec2Array(*first));
            quad->setTexCoordArray(3, new osg::Vec2Array(*second));
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            EXPECT_EQ(std::vector<osg::Vec2f>(reading.mArrays.mTexCoords.begin(), reading.mArrays.mTexCoords.end()),
                (std::vector<osg::Vec2f>{ osg::Vec2f(), osg::Vec2f(1.0f, 0.0f), osg::Vec2f(), osg::Vec2f() }));
            EXPECT_EQ(
                std::vector<osg::Vec2f>(reading.mArrays.mExtraTexCoords.begin(), reading.mArrays.mExtraTexCoords.end()),
                (std::vector<osg::Vec2f>{ osg::Vec2f(), osg::Vec2f(0.5f, 0.0f), osg::Vec2f(), osg::Vec2f() }));
            EXPECT_EQ(reading.mArrays.mUnitSets, (1u << 4) | (1u << 6)) << "a copy holding a NaN was a set of its own";
        }

        /// **Every distinct set a unit binds is read, each once, laid set after set**, as a replacer's window binds
        /// three: units two and four bind a second and a third set, unit three a copy of the second, and each unit
        /// reads its own in two bits, `k` for the `k`th set past the first. A fourth set past the first is more than
        /// the device names, and the mesh is refused by name rather than read off the wrong set.
        TEST(RtxMeshReaderTest, everySetAUnitBindsIsReadOnceAndAFifthIsRefused)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();
            const auto setOf = [](const float u) {
                osg::ref_ptr<osg::Vec2Array> set = new osg::Vec2Array(4);
                for (std::size_t vertex = 0; vertex < 4; ++vertex)
                    (*set)[vertex] = osg::Vec2f(u, static_cast<float>(vertex));
                return set;
            };
            quad->setTexCoordArray(0, setOf(0.0f));
            quad->setTexCoordArray(2, setOf(2.0f));
            quad->setTexCoordArray(3, setOf(2.0f));
            quad->setTexCoordArray(4, setOf(4.0f));

            ContentPreprocessor content;
            MeshReader reader;
            MeshReading reading;
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading).value(),
                MeshRead::Triangles);
            std::vector<osg::Vec2f> laid;
            for (const float u : { 2.0f, 4.0f })
                for (std::size_t vertex = 0; vertex < 4; ++vertex)
                    laid.push_back(osg::Vec2f(u, static_cast<float>(vertex)));
            EXPECT_EQ(
                std::vector<osg::Vec2f>(reading.mArrays.mExtraTexCoords.begin(), reading.mArrays.mExtraTexCoords.end()),
                laid);
            EXPECT_EQ(reading.mArrays.mUnitSets, (1u << 4) | (1u << 6) | (2u << 8))
                << "units two and three on the first set past the first, unit four on the second";
            EXPECT_EQ(extraSetsOf(reading.mArrays.mExtraTexCoords.size(), reading.mArrays.mPositions.size()), 2u);

            quad->setTexCoordArray(5, setOf(5.0f));
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading).value(),
                MeshRead::Triangles)
                << "three sets past the first, the most the device names";
            EXPECT_EQ(reading.mArrays.mUnitSets >> 10, 3u);

            quad->setTexCoordArray(6, setOf(6.0f));
            const Result<MeshRead, std::string> refused
                = reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading);
            ASSERT_FALSE(refused.isOk());
            EXPECT_EQ(refused.error(), "it binds more than 4 sets of texture coordinates");
        }

        /// The two halves land on one row: a mesh adopted from a reading is the mesh `resolve`
        /// would have added, and the drawable resolves to it afterwards rather than to a copy.
        TEST(RtxMeshReaderTest, anAdoptedReadingIsTheMeshResolveWouldHaveAddedAndResolveFindsIt)
        {
            osg::ref_ptr<osg::Geometry> quad = makeQuad();

            ContentPreprocessor content;
            MeshReader reader;
            MeshReading reading;
            ASSERT_EQ(reader.read(content, readDrawable(*quad, NodeKinds{}.of(*quad), {}), nullptr, reading).value(),
                MeshRead::Triangles);

            PackedStreams packed;
            const PackedMesh packedReading = packed.of(packed.append(reading.mArrays, reading.mShape));
            Resolving adopted;
            const MeshIndex mesh = adopted.mResolver.adopt(*quad, packedReading);
            EXPECT_EQ(mesh, MeshIndex(0));
            EXPECT_EQ(adopted.mStats.mMeshesAdded, 1u);

            Resolving resolved;
            EXPECT_EQ(
                resolved.mResolver.resolve(*quad, readDrawable(*quad, NodeKinds{}.of(*quad), {}), {}), MeshIndex(0));

            const SceneDesc& left = adopted.mScene;
            const SceneDesc& right = resolved.mScene;
            EXPECT_EQ(left.meshes().getRows()[MeshIndex(0)].mVertices.mCount,
                right.meshes().getRows()[MeshIndex(0)].mVertices.mCount);
            EXPECT_EQ(left.meshes().getRows()[MeshIndex(0)].mIndices.mCount,
                right.meshes().getRows()[MeshIndex(0)].mIndices.mCount);
            EXPECT_EQ(left.deformers().kindOf(left.meshes().getRows()[MeshIndex(0)]), Deform::None);
            const std::span<const osg::Vec3f> leftPositions = left.meshes().getArrival(MeshIndex(0)).mPositions;
            const std::span<const osg::Vec3f> rightPositions = right.meshes().getArrival(MeshIndex(0)).mPositions;
            const std::span<const std::uint32_t> leftIndices = left.meshes().getArrival(MeshIndex(0)).mIndices;
            const std::span<const std::uint32_t> rightIndices = right.meshes().getArrival(MeshIndex(0)).mIndices;
            EXPECT_EQ(std::vector(leftPositions.begin(), leftPositions.end()),
                std::vector(rightPositions.begin(), rightPositions.end()));
            EXPECT_EQ(std::vector(leftIndices.begin(), leftIndices.end()),
                std::vector(rightIndices.begin(), rightIndices.end()));

            // The walk meeting the drawable after the ring adopted it finds the ring's mesh.
            EXPECT_EQ(
                adopted.mResolver.resolve(*quad, readDrawable(*quad, NodeKinds{}.of(*quad), {}), {}), MeshIndex(0));
            EXPECT_EQ(adopted.mStats.mMeshesAdded, 1u) << "resolved to the mesh already held";
            EXPECT_EQ(adopted.mStats.mMeshesReused, 1u);

            // And adopting again holds rather than adds, answering the same mesh — and a hold is what
            // keeps the entry through a sweep the walk did not stamp it in.
            EXPECT_EQ(adopted.mResolver.adopt(*quad, packedReading), mesh);
            EXPECT_EQ(adopted.mStats.mMeshesAdded, 1u);

            adopted.mResolver.release(*quad);
            adopted.mResolver.release(*quad);

            // **A reading of a drawable the walk refused stands nothing**: a rope of lines the walk met and refused
            // is filed with no row, and a reading adopted under it, as a reader whose rules parted from the walk's
            // would hand one, answers no mesh and adds none, where it indexed the row a refusal has none of.
            osg::ref_ptr<osg::Geometry> rope = new osg::Geometry;
            rope->setVertexArray(makePositions({ osg::Vec3f(0.0f, 0.0f, 0.0f), osg::Vec3f(1.0f, 0.0f, 0.0f) }));
            rope->addPrimitiveSet(new osg::DrawArrays(GL_LINES, 0, 2));
            Resolving refusing;
            ASSERT_EQ(refusing.mResolver.resolve(*rope, readDrawable(*rope, NodeKinds{}.of(*rope), {}), {}), sNoRow);
            EXPECT_EQ(refusing.mResolver.adopt(*rope, packedReading), sNoRow);
            EXPECT_EQ(refusing.mStats.mMeshesAdded, 0u);
            EXPECT_TRUE(refusing.mScene.meshes().getRows().empty());
            refusing.mResolver.release(*rope);
        }
    }
}
