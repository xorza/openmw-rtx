#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Node>
#include <osg/Vec2i>
#include <osg/Vec3f>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/fakecontent.hpp>
#include <apps/components_tests/rtx/support/fakeland.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/refnum.hpp>
#include <components/misc/result.hpp>
#include <components/rtx/image/alpharange.hpp>
#include <components/rtx/mirror/cells/read/cellreader.hpp>
#include <components/rtx/mirror/cells/read/cellworld.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedground.hpp>
#include <components/rtx/mirror/cells/read/readermemory.hpp>
#include <components/rtx/mirror/templates/contentsource.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx::Testing
{
    namespace
    {
        /// Content whose one template is a morph the reader refuses: three vertices over a base
        /// target of two, which `MeshReader::read` throws on.
        class ShortMorph final : public ContentSource
        {
        public:
            osg::ref_ptr<const osg::Node> getTemplate(VFS::Path::NormalizedView) override { return mFace; }
            Result<osg::ref_ptr<const osg::Image>, std::string> getImage(VFS::Path::NormalizedView) override
            {
                return Err{ "no image reads from the file" };
            }

            osg::ref_ptr<osg::Group> mFace = [] {
                osg::ref_ptr<osg::Geometry> source = new osg::Geometry;
                source->setVertexArray(makePositions({ sUnitTriangle[0], sUnitTriangle[1], sUnitTriangle[2] }));
                source->addPrimitiveSet(makeTriangles({ 0, 1, 2 }));

                osg::ref_ptr<SceneUtil::MorphGeometry> morph = new SceneUtil::MorphGeometry;
                morph->setSourceGeometry(source);
                morph->addMorphTarget(new osg::Vec3Array(2), 1.0f);
                morph->addMorphTarget(new osg::Vec3Array(3), 0.0f);

                osg::ref_ptr<osg::Group> root = new osg::Group;
                root->addChild(morph);
                return root;
            }();
        };

        /// A record's model path is built once, however many references name it and however often the cell is
        /// read. **Two strings a static reference, on every read of every cell**, is what asking the storage and
        /// correcting the path came to: a town is a few hundred references to a few dozen models. Three
        /// references to one record, read three times: asked once.
        TEST(RtxCellReaderTest, aRecordsModelPathIsBuiltOnceWhateverNamesIt)
        {
            FakeLand land;
            FewStatics storage;
            for (std::uint32_t at = 0; at < 3; ++at)
                storage.mPlaced.push_back(
                    Placed{ .mCell = osg::Vec2i(0, 0), .mModel = "face", .mRefNum = ESM::RefNum{ at, 0 } });
            ShortMorph content;

            CellReader reader(CellWorld{ .mStorage = &storage,
                .mGround = &land,
                .mContent = &content,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId });
            for (std::int32_t pass = 0; pass < 3; ++pass)
                reader.giveBack(reader.read(osg::Vec2i(0, 0), {}));

            EXPECT_EQ(storage.mModelsAsked, 1) << "the storage was asked for a record's model more than once";
        }

        /// **A layer holds the image the content answers for its file, for as long as its cell is lent.** Two cells
        /// of grass and rock ask for three files each and are answered one image a file, which the content's cache
        /// keeps while anything holds it; given back, a cell lets go of every one. The rock's `_nh` carries a
        /// height, which is its format's to say, and the grass asks for none. A file that no longer reads keeps its
        /// layer and its path, for the texture table to stand in and refuse.
        TEST(RtxCellReaderTest, aLayerHoldsItsFilesImageWhileItsCellIsLent)
        {
            FakeLand land;
            land.mWithData = { osg::Vec2i(0, 0), osg::Vec2i(1, 0) };
            FewStatics storage;
            FewContent content;
            osg::ref_ptr<osg::Image> looseGrass = Testing::makeImage("", 4, 4, GL_RGB, GL_UNSIGNED_BYTE);
            content.mImages.put("textures/grass.dds", looseGrass);
            const std::int32_t unheld = looseGrass->referenceCount();
            CellReader reader(CellWorld{ .mStorage = &storage,
                .mGround = &land,
                .mContent = &content,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId });

            PreparedCell& west = reader.read(osg::Vec2i(0, 0), {});
            EXPECT_EQ(content.mImages.getOpened(), 3u) << "grass, rock and the rock's normal map";
            PreparedCell& east = reader.read(osg::Vec2i(1, 0), {});
            EXPECT_EQ(content.mImages.getOpened(), 6u) << "each layer of each cell asks the content";

            ASSERT_EQ(east.mGround.mLayers.size(), 2u);
            const PreparedLayer& grass = east.mGround.mLayers[0];
            const PreparedLayer& rock = east.mGround.mLayers[1];
            EXPECT_EQ(grass.mPath, "textures/grass.dds");
            EXPECT_EQ(rock.mPath, "textures/rock_diffusespec.dds");
            EXPECT_EQ(rock.mNormalPath, "textures/rock_nh.dds");
            EXPECT_EQ(grass.mImage, looseGrass) << "the file is held as it was read";
            EXPECT_EQ(grass.mImage, west.mGround.mLayers[0].mImage) << "one image of one file";
            EXPECT_EQ(looseGrass->referenceCount(), unheld + 2) << "a hold a cell";
            ASSERT_NE(rock.mNormalImage, nullptr);
            EXPECT_EQ(rock.mNormalImage->getFileName(), "textures/rock_nh.dds");
            ASSERT_TRUE(rock.mRelief.has_value()) << "an `_nh` of four channels carries a height";
            EXPECT_EQ(*rock.mRelief, (AlphaRange{ .mLow = 128, .mHigh = 128 })) << "the grey every texel holds";
            EXPECT_FALSE(grass.mRelief.has_value());
            EXPECT_TRUE(grass.mNormalPath.empty());
            EXPECT_EQ(grass.mNormalImage, nullptr);

            reader.giveBack(west);
            EXPECT_EQ(looseGrass->referenceCount(), unheld + 1);
            reader.giveBack(east);
            EXPECT_EQ(looseGrass->referenceCount(), unheld) << "a cell given back still holds its layers' images";

            content.mImages.lose("textures/grass.dds");
            PreparedCell& again = reader.read(osg::Vec2i(0, 0), {});
            EXPECT_EQ(content.mImages.getOpened(), 9u);
            ASSERT_EQ(again.mGround.mLayers.size(), 2u);
            EXPECT_EQ(again.mGround.mLayers[0].mImage, nullptr);
            EXPECT_EQ(again.mGround.mLayers[0].mPath, "textures/grass.dds");
            reader.giveBack(again);
        }

        /// **A model's room is counted where it stands: lent to a cell, then spare, never both.**
        /// `reuse` keeps the buffers, so the room the tree grew to leaves the lent figure and
        /// reappears whole in the spare one when its one holder gives it back.
        /// And a model the walk refused, which no cell holds, is counted as filed and never as lent.
        /// **A model whose every reference stands at no number is not read at all**: the fern's one reference is
        /// refused by its path before its model is asked for, where the model was read, filed with its parts and,
        /// lent to no cell, never given back.
        TEST(RtxCellReaderTest, aModelsRoomIsCountedLentThenSpareAndNeverBoth)
        {
            FakeLand land;
            FewStatics storage;
            storage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(0, 0), .mModel = "tree.nif" });
            storage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(0, 0), .mModel = "broken.nif" });
            storage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(0, 0),
                .mModel = "fern.nif",
                .mPosition = osg::Vec3f(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f) });
            FewContent content;
            CellReader reader(CellWorld{ .mStorage = &storage,
                .mGround = &land,
                .mContent = &content,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId });

            const ReaderMemory none = reader.measure();
            EXPECT_EQ(none.mLentModels + none.mSpareModels, 0u);
            EXPECT_EQ(none.mLentBytes + none.mSpareBytes, 0u);

            PreparedCell& cell = reader.read(osg::Vec2i(0, 0), {});
            ASSERT_EQ(cell.mModels.size(), 1u);
            ASSERT_EQ(cell.mRefusals.size(), 2u) << "the broken model, and the fern at no number";
            EXPECT_EQ(cell.mRefusals[1].mName, "meshes/fern.nif");
            EXPECT_EQ(cell.mRefusals[1].mWhy,
                "a reference of it stands at a position, a rotation or a scale that is not a number");
            PreparedModel& tree = *cell.mModels.front();
            ASSERT_FALSE(tree.mParts.empty()) << "the sheet was read";
            const std::size_t positions = tree.readingOf(tree.mParts.front()).mPositions.size();
            ASSERT_GT(positions, 0u);

            const ReaderMemory lent = reader.measure();
            EXPECT_EQ(lent.mLentModels, 1u);
            EXPECT_EQ(lent.mSpareModels, 0u);
            EXPECT_EQ(lent.mFiledModels, 1u) << "the broken model, which no cell holds, and never the fern";
            EXPECT_EQ(lent.mLentBytes, tree.getRoomBytes());
            EXPECT_EQ(lent.mSpareBytes, 0u);
            // What it fills of the room: its positions among it, and never past the room.
            EXPECT_EQ(lent.mLentContentBytes, tree.getContentBytes());
            EXPECT_GE(lent.mLentContentBytes, positions * sizeof(osg::Vec3f));
            EXPECT_LE(lent.mLentContentBytes, lent.mLentBytes);
            EXPECT_LE(lent.mFiledContentBytes, lent.mFiledBytes);

            reader.giveBack(tree);
            reader.giveBack(cell);

            const ReaderMemory spare = reader.measure();
            EXPECT_EQ(spare.mLentModels, 0u);
            EXPECT_EQ(spare.mSpareModels, 1u);
            EXPECT_EQ(spare.mFiledModels, 1u);
            EXPECT_EQ(spare.mFiledBytes, lent.mFiledBytes);
            EXPECT_EQ(spare.mLentBytes, 0u);
            EXPECT_EQ(spare.mSpareBytes, lent.mLentBytes) << "the spare keeps the room the lent model grew to";
            EXPECT_EQ(spare.mLentContentBytes, 0u) << "a spare holds no model";
            EXPECT_EQ(spare.mFiledContentBytes, lent.mFiledContentBytes);
        }

        /// **A model the walk refuses costs the reader nothing it keeps.** The reference is left
        /// out and named, as `CellReader::read` promises, and the spare the attempt was made in
        /// goes back to the pool: read again, the cell takes no second spare and the template is
        /// held by nothing. Before `Spares::take` took the fill, every read of a cell naming such a
        /// model lost one spare, each holding the template.
        TEST(RtxCellReaderTest, aModelTheWalkRefusesLeavesNoSpareTakenAndNoTemplateHeld)
        {
            FakeLand land;
            FewStatics storage;
            storage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(0, 0), .mModel = "face" });
            ShortMorph content;

            CellReader reader(CellWorld{ .mStorage = &storage,
                .mGround = &land,
                .mContent = &content,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId });

            const std::int32_t held = content.mFace->referenceCount();
            for (std::int32_t pass = 0; pass < 3; ++pass)
            {
                PreparedCell& cell = reader.read(osg::Vec2i(0, 0), {});
                EXPECT_TRUE(cell.mModels.empty()) << "a model the walk refused was named";
                EXPECT_TRUE(cell.mRefs.empty());
                reader.giveBack(cell);

                EXPECT_EQ(content.mFace->referenceCount(), held)
                    << "read " << pass + 1 << " kept a hold on the template";
            }
        }
    }
}
