#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <semaphore>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/FrontFace>
#include <osg/GL>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/LOD>
#include <osg/Material>
#include <osg/Math>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Matrixf>
#include <osg/Node>
#include <osg/Quat>
#include <osg/Sequence>
#include <osg/Switch>
#include <osg/Vec2i>
#include <osg/Vec3d>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/Vec4i>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/allocations.hpp>
#include <apps/components_tests/rtx/support/bound.hpp>
#include <apps/components_tests/rtx/support/death.hpp>
#include <apps/components_tests/rtx/support/fakeland.hpp>
#include <apps/components_tests/rtx/support/geometry.hpp>
#include <apps/components_tests/rtx/support/graph.hpp>
#include <apps/components_tests/rtx/support/image.hpp>
#include <apps/components_tests/rtx/support/testtexture.hpp>
#include <components/esm/position.hpp>
#include <components/esm/refid.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/refnum.hpp>
#include <components/misc/constants.hpp>
#include <components/misc/convert.hpp>
#include <components/misc/result.hpp>
#include <components/nifosg/autotransform.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/frame/camera.hpp>
#include <components/rtx/image/alpharange.hpp>
#include <components/rtx/image/textureencoding.hpp>
#include <components/rtx/image/texturewrap.hpp>
#include <components/rtx/mirror/cells/cellplacer.hpp>
#include <components/rtx/mirror/cells/cellstreamer.hpp>
#include <components/rtx/mirror/cells/read/cellgrid.hpp>
#include <components/rtx/mirror/cells/read/cellreader.hpp>
#include <components/rtx/mirror/cells/read/cellworld.hpp>
#include <components/rtx/mirror/cells/read/groundcoversource.hpp>
#include <components/rtx/mirror/cells/read/preparedcell.hpp>
#include <components/rtx/mirror/cells/read/preparedgrass.hpp>
#include <components/rtx/mirror/cells/read/preparedground.hpp>
#include <components/rtx/mirror/cells/read/readermemory.hpp>
#include <components/rtx/mirror/cells/ringstanding.hpp>
#include <components/rtx/mirror/cells/supply/cellsupply.hpp>
#include <components/rtx/mirror/cells/worldaround.hpp>
#include <components/rtx/mirror/extractionstats.hpp>
#include <components/rtx/mirror/lightbuilder.hpp>
#include <components/rtx/mirror/sceneextractor.hpp>
#include <components/rtx/mirror/templates/contentsource.hpp>
#include <components/rtx/mirror/templates/nightday.hpp>
#include <components/rtx/mirror/templates/preparedmodel.hpp>
#include <components/rtx/preprocess/contentpass.hpp>
#include <components/rtx/preprocess/contentstats.hpp>
#include <components/rtx/scene/compositequeue.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/rtx/scene/material.hpp>
#include <components/rtx/scene/mesh.hpp>
#include <components/rtx/scene/placementkey.hpp>
#include <components/rtx/scene/placementtable.hpp>
#include <components/rtx/scene/refusal.hpp>
#include <components/rtx/scene/refusals.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/scene/sceneidentities.hpp>
#include <components/rtx/scene/sceneorigin.hpp>
#include <components/rtx/scene/texturetable.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/sceneutil/extradata.hpp>
#include <components/sceneutil/lightcommon.hpp>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/morphgeometry.hpp>
#include <components/sceneutil/positionattitudetransform.hpp>
#include <components/terrain/objectstorage.hpp>
#include <components/terrain/pagedcellref.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx::Testing
{
    namespace
    {
        /// What residency says of a chunk's layers where every texture stands.
        class EveryLayerStands final : public LayerStanding
        {
        public:
            bool stands(TextureIndex /*texture*/) const override { return true; }
        };
    }

    namespace
    {
        constexpr float sCellSize = static_cast<float>(Constants::CellSizeInUnits);

        /// One reference a storage stands.
        struct Placed
        {
            osg::Vec2i mCell;
            const char* mModel = nullptr;
            ESM::RefNum mRefNum{};
            osg::Vec3f mPosition{};
            osg::Vec3f mRotation{};
            float mScale = 1.0f;

            /// A tree's model scale (its `BNAM`), which the paging multiplies into `mScale` per axis.
            osg::Vec3f mModelScale{ 1.0f, 1.0f, 1.0f };

            std::uint32_t mGate = Terrain::sNoGate;
        };

        /// One `LIGH` reference a storage stands, and the record it names. The id is the record's
        /// own, so two lamps with two records are two ids.
        struct Lit
        {
            osg::Vec2i mCell;
            const char* mRecord = nullptr;
            ESM::RefNum mRefNum;
            osg::Vec3f mPosition{};
            std::uint32_t mGate = Terrain::sNoGate;
        };

        /// A `LIGH` record reduced the way the engine reduces one: a white lamp of radius 100,
        /// carrying `flags`.
        SceneUtil::LightCommon describeLamp(std::int32_t flags)
        {
            ESM::Light record;
            record.mData.mRadius = 100;
            record.mData.mColor = 0x00FFFFFF;
            record.mData.mFlags = flags;
            return SceneUtil::LightCommon(record);
        }

        /// A storage of a handful of statics and lamps, each in a cell of its own choosing. One
        /// walk of a cell answers both kinds, as the game's does, and a lamp is a reference whose
        /// record `getLight` knows.
        class FewStatics final : public Terrain::ObjectStorage
        {
        public:
            std::vector<Placed> mPlaced;
            std::vector<Lit> mLit;

            /// Whether a walk of a cell throws, which is a reader that fails on its own thread.
            bool mThrows = false;

            /// The records the lamps name: `lit` burns where it stands, `unlit` is off by default,
            /// `flame` flickers and `dark` takes light away.
            std::map<std::string, SceneUtil::LightCommon> mRecords{
                { "lit", describeLamp(0) },
                { "unlit", describeLamp(ESM::Light::OffDefault) },
                { "flame", describeLamp(ESM::Light::Flicker) },
                { "dark", describeLamp(ESM::Light::Negative) },
            };

            std::unique_ptr<Terrain::RefCollector> makeCollector() const override
            {
                return std::make_unique<Terrain::RefCollector>();
            }

            void collect(float, const osg::Vec2i& startCell, ESM::RefId, Terrain::RefKinds kinds,
                Terrain::RefCollector&, std::vector<Terrain::PagedCellRef>& into) const override
            {
                mCollected.fetch_add(1);
                mCollected.notify_all();
                if (mThrows)
                    throw std::runtime_error("a storage that cannot be read");

                into.clear();

                if (Terrain::holds(kinds, Terrain::RefKinds::Paged))
                    for (const Placed& placed : mPlaced)
                        if (placed.mCell == startCell)
                            into.push_back(Terrain::PagedCellRef{
                                .mRefId = ESM::RefId::stringRefId(placed.mModel),
                                .mRefNum = placed.mRefNum,
                                .mPosition = placed.mPosition,
                                .mRotation = placed.mRotation,
                                .mScale = osg::componentMultiply(
                                    osg::Vec3f(placed.mScale, placed.mScale, placed.mScale), placed.mModelScale),
                                .mGate = placed.mGate,
                            });

                if (Terrain::holds(kinds, Terrain::RefKinds::Lit))
                    for (const Lit& lamp : mLit)
                        if (lamp.mCell == startCell)
                            into.push_back(Terrain::PagedCellRef{
                                .mRefId = ESM::RefId::stringRefId(lamp.mRecord),
                                .mRefNum = lamp.mRefNum,
                                .mPosition = lamp.mPosition,
                                .mGate = lamp.mGate,
                            });
            }

            std::optional<SceneUtil::LightCommon> getLight(const ESM::RefId& id) const override
            {
                const auto found = mRecords.find(id.getRefIdString());
                return found != mRecords.end() ? std::optional(found->second) : std::nullopt;
            }

            /// The record's id doubles as its model here.
            VFS::Path::Normalized getModel(const ESM::RefId& id) const override
            {
                ++mModelsAsked;
                return VFS::Path::Normalized(id.getRefIdString());
            }

            /// How many times `getModel` was asked, which a reader asks once a record.
            mutable std::int32_t mModelsAsked = 0;

            /// How many walks of a cell the reading thread began, which it begins once the cell
            /// before is handed over.
            mutable std::atomic<std::size_t> mCollected{ 0 };
        };

        /// One plant a groundcover file places, a `grass` each.
        struct Grown
        {
            osg::Vec2i mCell;
            osg::Vec3f mPosition{};
            std::uint32_t mIndex = 0;
        };

        /// Groundcover of a handful of plants, each in a cell of its own choosing. The record
        /// `grass` names the fern's model, under `meshes/` as the store corrects it.
        class FewPlants final : public GroundcoverSource
        {
        public:
            std::vector<Grown> mGrown;

            std::unique_ptr<Terrain::RefCollector> makeCollector() const override
            {
                return std::make_unique<Terrain::RefCollector>();
            }

            void collect(
                const osg::Vec2i& cell, Terrain::RefCollector&, std::vector<Terrain::PagedCellRef>& into) const override
            {
                for (const Grown& grown : mGrown)
                    if (grown.mCell == cell)
                        into.push_back(Terrain::PagedCellRef{
                            .mRefId = ESM::RefId::stringRefId("grass"),
                            .mRefNum = ESM::RefNum{ grown.mIndex, 0 },
                            .mPosition = grown.mPosition,
                        });
            }

            VFS::Path::NormalizedView modelOf(const ESM::RefId& record) const override
            {
                return record == ESM::RefId::stringRefId("grass") ? VFS::Path::NormalizedView(mFern)
                                                                  : VFS::Path::NormalizedView();
            }

            bool lampLit() const override { return mLampLit; }

            /// `[Groundcover] point lighting`.
            bool mLampLit = true;

        private:
            VFS::Path::Normalized mFern{ "meshes/fern.nif" };
        };

        /// Templates by name — square sheets of a radius the size rule can be asked about, each
        /// lifted under a transform of its own — and an image for every path the ground asks.
        class FewContent final : public ContentSource
        {
        public:
            /// By the corrected path, which is what a reader asks for: `correctMeshPath` puts
            /// every model under `meshes/`.
            osg::ref_ptr<const osg::Node> getTemplate(VFS::Path::NormalizedView path) override
            {
                if (path.value() == "meshes/tree.nif")
                    return mTree;
                if (path.value() == "meshes/fern.nif")
                    return mFern;
                if (path.value() == "meshes/mirrored.nif")
                    return mMirrored;
                if (path.value() == "meshes/window.nif")
                    return mWindow;
                if (path.value() == "meshes/glow.nif")
                    return mGlow;
                if (path.value() == "meshes/ember.nif")
                    return mEmber;
                if (path.value() == "meshes/panel.nif")
                    return mPanel;
                if (path.value() == "meshes/flame" || path.value() == "meshes/dark")
                    return mLantern;
                if (path.value() == "meshes/broken.nif")
                {
                    ++mBrokenAsked;
                    return mBroken;
                }
                const auto more = mMore.find(path.value());
                return more != mMore.end() ? more->second : nullptr;
            }

            Result<osg::ref_ptr<const osg::Image>, std::string> getImage(const VFS::Path::NormalizedView path) override
            {
                return mImages.get(path);
            }

            ImagesByPath mImages;

            /// A four-by-four grey with one level, which is an image the ring has a chain to build
            /// for and a shading to estimate.
            osg::ref_ptr<osg::Image> mBark = [] {
                osg::ref_ptr<osg::Image> image = Testing::makeImage("textures/bark.dds", 4, 4);
                std::fill_n(image->data(), image->getTotalSizeInBytes(), static_cast<std::uint8_t>(128));
                return image;
            }();

            osg::ref_ptr<osg::Group> mTree = makeSheet(300.0f, 5.0f);
            osg::ref_ptr<osg::Group> mFern = makeSheet(20.0f, 5.0f);

            /// A tree's sheet under a clockwise front, as a content file's `NiStencilProperty` states one.
            osg::ref_ptr<osg::Group> mMirrored = [this] {
                osg::ref_ptr<osg::Group> root = makeSheet(300.0f, 5.0f);
                root->getOrCreateStateSet()->setAttribute(new osg::FrontFace(osg::FrontFace::CLOCKWISE));
                return root;
            }();

            /// A sheet 512 units square laid with its texture once, (0,0) to (1,1): each triangle spans twice an area
            /// of 512² = 2^18 units and of 1 in its coordinates, so its UV density is 2^-18 and its footprint, half the
            /// log of that, -9.
            osg::ref_ptr<osg::Group> mPanel = [this] {
                osg::ref_ptr<osg::Group> root = makeSheet(256.0f, 0.0f);
                osg::Geometry& sheet = *root->getChild(0)->asGroup()->getChild(0)->asGeometry();
                osg::ref_ptr<osg::Vec2Array> coords = new osg::Vec2Array;
                for (const osg::Vec2f corner :
                    { osg::Vec2f(0.0f, 0.0f), osg::Vec2f(1.0f, 0.0f), osg::Vec2f(1.0f, 1.0f), osg::Vec2f(0.0f, 1.0f) })
                    coords->push_back(corner);
                sheet.setTexCoordArray(0, coords, osg::Array::BIND_PER_VERTEX);
                return root;
            }();

            /// A fern's sheet that glows, which the size rule never thins.
            osg::ref_ptr<osg::Group> mEmber = [this] {
                osg::ref_ptr<osg::Material> glow = new osg::Material;
                glow->setEmission(osg::Material::FRONT_AND_BACK, osg::Vec4f(1.0f, 0.5f, 0.0f, 1.0f));

                osg::ref_ptr<osg::Group> root = makeSheet(20.0f, 5.0f);
                root->getOrCreateStateSet()->setAttribute(glow);
                return root;
            }();

            /// The model of the `flame` and the `dark` lamps: a sheet eight units across that glows, and its
            /// `AttachLight` 30 units up under a transform 10 units along x — `sLanternAnchor`.
            osg::ref_ptr<osg::Group> mLantern = [this] {
                osg::ref_ptr<osg::MatrixTransform> anchor
                    = new osg::MatrixTransform(osg::Matrix::translate(0.0f, 0.0f, 30.0f));
                anchor->setName("AttachLight");
                osg::ref_ptr<osg::MatrixTransform> along
                    = new osg::MatrixTransform(osg::Matrix::translate(10.0f, 0.0f, 0.0f));
                along->addChild(anchor);

                osg::ref_ptr<osg::Material> glow = new osg::Material;
                glow->setEmission(osg::Material::FRONT_AND_BACK, osg::Vec4f(1.0f, 0.5f, 0.0f, 1.0f));

                osg::ref_ptr<osg::Group> root = makeSheet(4.0f, 5.0f);
                root->getOrCreateStateSet()->setAttribute(glow);
                root->addChild(along);
                return root;
            }();

            /// A `NightDaySwitch` of two sheets, the day's lifted five units and the night's seven,
            /// whose file opens on the night's.
            osg::ref_ptr<osg::Group> mWindow = [this] {
                osg::ref_ptr<osg::Switch> branches = new osg::Switch;
                branches->setName(Constants::NightDayLabel);
                branches->addChild(makeSheet(300.0f, 5.0f), false);
                branches->addChild(makeSheet(300.0f, 7.0f), true);

                osg::ref_ptr<osg::Group> root = new osg::Group;
                root->addChild(branches);
                return root;
            }();

            /// A lantern's glow card: a sheet lifted 20 units in the frame of a billboard 60 units up, which turns the
            /// lift with it, so where the sheet stands says where the billboard faces.
            osg::ref_ptr<osg::Group> mGlow = [this] {
                osg::ref_ptr<NifOsg::AutoTransform> billboard = new NifOsg::AutoTransform;
                billboard->setScale(1.0f);
                billboard->setRotation(osg::Quat());
                billboard->setTranslation(osg::Vec3f(0.0f, 0.0f, 60.0f));
                billboard->addChild(makeSheet(40.0f, 20.0f));

                osg::ref_ptr<osg::Group> root = new osg::Group;
                root->addChild(billboard);
                return root;
            }();

            /// A template whose triangles name a vertex it does not have, and how often it was
            /// asked for.
            osg::ref_ptr<osg::Group> mBroken = [] {
                osg::ref_ptr<osg::Group> root = new osg::Group;
                root->addChild(makeIndexPastItsVertices());
                return root;
            }();
            std::uint32_t mBrokenAsked = 0;

            /// What a test stands beside the models above, by the corrected path.
            std::map<std::string, osg::ref_ptr<osg::Group>, std::less<>> mMore;

            /// A square sheet `extent` to a side, painted with the bark and lifted `lift` under a transform of its
            /// own, under a root.
            osg::ref_ptr<osg::Group> makeSheet(float extent, float lift) const
            {
                osg::ref_ptr<osg::Geometry> sheet = new osg::Geometry;
                const auto corners = sheetAt(extent, 0.0f);
                sheet->setVertexArray(makePositions({ corners[0], corners[1], corners[2], corners[3] }));
                sheet->addPrimitiveSet(makeTriangles({ 0, 1, 2, 0, 2, 3 }));
                paint(*sheet->getOrCreateStateSet(), *mBark);

                osg::ref_ptr<osg::MatrixTransform> lifted
                    = new osg::MatrixTransform(osg::Matrix::translate(0.0f, 0.0f, lift));
                lifted->addChild(sheet);

                osg::ref_ptr<osg::Group> root = new osg::Group;
                root->addChild(lifted);
                return root;
            }
        };

        /// Where the `flame` lamp's model attaches its light — `FewContent::mLantern`.
        const osg::Vec3f sLanternAnchor(10.0f, 0.0f, 30.0f);

        /// Where the game stands a clone of a reference: the transform `MWRender::Objects` builds,
        /// turned as `MWWorld::Scene` turns it, through the record's own three angles — where the
        /// ring turns it through the paging's vector of them.
        osg::Matrixf gameStands(const Placed& placed)
        {
            ESM::Position position{};
            position.rot[0] = placed.mRotation.x();
            position.rot[1] = placed.mRotation.y();
            position.rot[2] = placed.mRotation.z();

            osg::ref_ptr<SceneUtil::PositionAttitudeTransform> stand = new SceneUtil::PositionAttitudeTransform;
            stand->setPosition(placed.mPosition);
            stand->setAttitude(Misc::Convert::makeOsgQuat(position));
            stand->setScale(
                osg::componentMultiply(osg::Vec3f(placed.mScale, placed.mScale, placed.mScale), placed.mModelScale));

            osg::Matrix matrix;
            stand->computeLocalToWorldMatrix(matrix, nullptr);
            return osg::Matrixf(matrix);
        }

        /// The number of cells some point of which lies nearer than `reach` cells to an eye at the
        /// centre of its own cell — the disc `withinReach` draws. A cell `dx` columns over has its
        /// nearest point `|dx| - 0.5` cells away, and one in the eye's own column has it at nought.
        constexpr std::uint32_t cellsWithin(const float reach)
        {
            const auto nearest = [](const std::int32_t away) {
                return away == 0 ? 0.0f : static_cast<float>(away < 0 ? -away : away) - 0.5f;
            };

            std::uint32_t count = 0;
            const std::int32_t span = static_cast<std::int32_t>(reach) + 1;
            for (std::int32_t dx = -span; dx <= span; ++dx)
                for (std::int32_t dy = -span; dy <= span; ++dy)
                {
                    const float ax = nearest(dx);
                    const float ay = nearest(dy);
                    if (ax * ax + ay * ay < reach * reach)
                        ++count;
                }

            return count;
        }

        /// The placed disc at a reach of four cells, and the prepared disc a cell wider. A square
        /// of nine by nine held twelve more, every one of them behind the air that closes at the
        /// reach.
        constexpr std::uint32_t sPlacedCells = cellsWithin(4.0f);
        constexpr std::uint32_t sPreparedCells = cellsWithin(5.0f);
        static_assert(sPlacedCells == 69 && sPreparedCells == 101);

        /// A world with nothing on its graph and a ring beside it, walked from a fixed eye. Every
        /// cell of the land has a record, so every cell stands two ground types.
        class RtxCellStreamerTest : public ::testing::Test
        {
        protected:
            RtxCellStreamerTest()
            {
                for (std::int32_t x = -8; x <= 30; ++x)
                    for (std::int32_t y = -8; y <= 30; ++y)
                        mLand.mWithData.emplace_back(x, y);

                mRing.setMinSize(0.0f);
                mRing.setSettled(true);

                mAround.mReach = 4.0f * sCellSize;
                mAround.mActiveGrid = osg::Vec4i(-1, -1, 2, 2);
                mAround.mEye = osg::Vec3f(0.5f * sCellSize, 0.5f * sCellSize, 0.0f);
                mAround.mExterior = true;
            }

            /// What `WorldMirror::detach` does, asked of every scenario: the ring told of no
            /// world, its holds given back, the extractor swept — and the scene then empty, or a
            /// row of this world outlived it.
            void TearDown() override
            {
                mRing.follow(WorldAround{});
                mExtractor.detach(mRing);
                EXPECT_TRUE(mScene.isEmpty()) << "a world detached and still standing rows";
            }

            void start(const ESM::RefId worldspace = ESM::Cell::sDefaultWorldspaceId)
            {
                mAround.mWorld = Rtx::CellWorld{
                    .mStorage = &mStorage,
                    .mGround = &mLand,
                    .mContent = &mContent,
                    .mGroundcover = mGroundcover,
                    .mWorldspace = worldspace,
                    .mMask = ~0u,
                    .mAbove = mEmpty->getStateSet(),
                };
                mRing.follow(mAround);
            }

            /// Says where the eye stands and what the game holds around it, as one value.
            void around(const osg::Vec3f& eye, const osg::Vec4i& grid)
            {
                mAround.mEye = eye;
                mAround.mActiveGrid = grid;
                mRing.follow(mAround);
            }

            /// The same for a grid the game moved without the eye moving with it.
            void around(const osg::Vec4i& grid) { around(mAround.mEye, grid); }

            /// One frame's walk, which is where the ring adopts, places and stamps. The lists a walk
            /// refills wholesale are emptied first, as a frame empties them.
            ExtractionStats walk(std::size_t frame)
            {
                mScene.clearPlacement();
                mRing.follow(mAround);
                const ExtractionStats stats
                    = mExtractor.extractWorld(*mEmpty, 0, WalkTold{ .mFrame = frame, .mEye = mEye }, mRing);
                mScene.placements().advance();
                return stats;
            }

            /// Walks until the ring has adopted every cell the band wants, and answers what those walks came to.
            ///
            /// **A walk adopts one cell, settled or not**, so a band of `sPreparedCells` is that many walks
            /// (`CellStreamer::setSettled` says why the settled rule is the wait and not the count). What a walk added
            /// is summed, and what stands is the last walk's: summing the standing counts would count the whole
            /// ring once for every walk it took to build.
            ExtractionStats fill()
            {
                ExtractionStats total;
                ExtractionStats last;
                // A walk a cell and one to see none added, and room past them for a cell walked twice.
                const std::size_t most = 4 * sPreparedCells + 16;
                std::size_t walks = 0;
                do
                {
                    if (walks++ == most)
                    {
                        ADD_FAILURE() << "the ring still adopted cells after " << most << " walks";
                        break;
                    }
                    last = walk(mWalked++);
                    total += last;
                } while (last.mMeshesAdded > 0);

                total.mDistantStatics = last.mDistantStatics;
                total.mGroundCells = last.mGroundCells;
                total.mInstances = last.mInstances;
                total.mLights = last.mLights;
                total.mGroundcover = last.mGroundcover;
                return total;
            }

            std::uint32_t placed() const { return mScene.placements().getCounts().mPlaced; }

            /// The height of every placement standing above fifty units, lowest first: what a test
            /// lifted its statics to, apart from the ground at nought.
            std::vector<float> lifted() const
            {
                std::vector<float> heights;
                mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                    const auto height = static_cast<float>(row.mInstance.mTransform.getTrans().z());
                    if (height > 50.0f)
                        heights.push_back(height);
                });
                std::sort(heights.begin(), heights.end());
                return heights;
            }

            /// The placement standing the ground of `cell`, which is the one translated to the
            /// cell's centre.
            std::optional<MeshInstance> groundOf(const osg::Vec2i& cell) const
            {
                const osg::Vec3f centre((static_cast<float>(cell.x()) + 0.5f) * sCellSize,
                    (static_cast<float>(cell.y()) + 0.5f) * sCellSize, 0.0f);

                std::optional<MeshInstance> found;
                mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                    if (!found.has_value() && row.mInstance.mTransform.getTrans() == Misc::WorldPosition(centre))
                        found = row.mInstance;
                });
                return found;
            }

            /// The frame the next walk is for, so every walk of a test is a frame of its own.
            std::size_t mWalked = 1;

            WorldAround mAround;

            /// The world's groundcover, which `start` hands the world: none unless a test grows some.
            GroundcoverSource* mGroundcover = nullptr;

            FewStatics mStorage;
            FakeLand mLand;
            FewContent mContent;
            osg::ref_ptr<osg::Group> mEmpty = new osg::Group;

            /// What the rock's second layer is flagged as, walked from the start.
            std::uint32_t rockLayer()
            {
                start();
                fill();
                const std::optional<MeshInstance> far = groundOf(osg::Vec2i(3, 0));
                EXPECT_TRUE(far.has_value());
                if (!far.has_value())
                    return 0;
                const Material& material = mScene.materials().getRows()[far->mMaterial];
                return material.mLayers.in(mScene.materials().getLayers())[1].mFlags;
            }

            /// Room past what any test here stands, as a world's scene has room past its content: a table that
            /// grew on a crossing would be the test's and not the ring's.
            static constexpr SceneRoom sRingRoom{ .mPlacements = 1u << 13,
                .mMeshes = 1u << 11,
                .mDeformers = 1u << 6,
                .mMaterials = 1u << 11,
                .mTextures = 1u << 11,
                .mLayers = 1u << 11,
                .mMasks = 1u << 20,
                .mRigRuns = 1u << 8,
                .mInfluences = 1u << 8,
                .mOffsets = 1u << 8,
                .mPoseWords = 1u << 8,
                .mBindVertices = 1u << 8 };

            WalkContext mContext{};
            SceneIdentities mIdentities;
            SceneDesc mScene{ mIdentities, sRingRoom };
            SceneExtractor mExtractor{ mScene, mContext, sWorldExtractorRoom, HoldTier::Shown };
            CellStreamer mRing{ mExtractor };

            /// The eye every `walk` is told, which a test of the turn sets: none unless it does.
            std::optional<ViewBasis> mEye;
        };

        /// **A `_diffusespec` is an authored albedo** with its roughness in alpha, as the PBR packs ship
        /// every one, and bound as a colour, as every layer's diffuse is.
        TEST_F(RtxCellStreamerTest, aDiffusespecIsAnAuthoredAlbedo)
        {
            EXPECT_EQ(rockLayer(), Shaders::LAYER_AUTHORED | Shaders::LAYER_PARALLAX);
        }

        /// **A ring is walked by the extractor it adopts through and no other**: one made on another
        /// adopts its rows into that extractor's scene inside this one's walk.
        TEST_F(RtxCellStreamerTest, aRingIsWalkedOnlyByTheExtractorItAdoptsThrough)
        {
            SceneIdentities identities;
            WalkContext context{};
            SceneDesc other(identities);
            SceneExtractor stranger(other, context, sWorldExtractorRoom, HoldTier::Shown);
            expectAssertDies([&] { stranger.extractWorld(*mEmpty, 0, WalkTold{ .mFrame = 1 }, mRing); },
                "a ring made on another extractor adopts into its scene");
        }

        /// **A ring that ends gives its holds back, detached or not**: the adopter outlives it, and a
        /// ring that went with no `detach` left the rows it held standing in the scene after the
        /// sweep. One ring of its own, walked until its band stands whole, then ended.
        TEST_F(RtxCellStreamerTest, aRingThatEndsGivesItsHoldsBackWithoutADetach)
        {
            start();
            std::optional<CellStreamer> ring(std::in_place, mExtractor);
            ring->setMinSize(0.0f);
            ring->setSettled(true);
            std::size_t frame = 0;
            ExtractionStats walked;
            do
            {
                ASSERT_LT(frame, 4 * sPreparedCells + 16) << "the ring still adopted cells";
                mScene.clearPlacement();
                ring->follow(mAround);
                walked = mExtractor.extractWorld(*mEmpty, 0, WalkTold{ .mFrame = frame++ }, *ring);
                mScene.placements().advance();
            } while (walked.mMeshesAdded > 0);
            ASSERT_EQ(ring->getHeldCellCount(), sPreparedCells);

            ring.reset();
            mScene.clearPlacement();
            mExtractor.retire();
            EXPECT_TRUE(mScene.isEmpty()) << "an ended ring's rows outlived it";
        }

        /// **A ring stopped while an exception unwinds drops nothing**: its reader is joined, and every cell it held
        /// is still held, where telling it of no world ran every drop against a scene the throw had left half way.
        /// A scene, an extractor and a ring of the test's own, since what a throw leaves standing stands for good.
        TEST_F(RtxCellStreamerTest, aRingStoppedUnderAThrowDropsNothing)
        {
            start();
            std::size_t heldAtStop = 0;
            try
            {
                SceneIdentities identities;
                WalkContext context{};
                SceneDesc scene(identities);
                SceneExtractor extractor(scene, context, sWorldExtractorRoom, HoldTier::Shown);
                CellStreamer ring(extractor);
                ring.setMinSize(0.0f);
                ring.setSettled(true);
                std::size_t frame = 0;
                ExtractionStats walked;
                do
                {
                    ASSERT_LT(frame, 4 * sPreparedCells + 16) << "the ring still adopted cells";
                    scene.clearPlacement();
                    ring.follow(mAround);
                    walked = extractor.extractWorld(*mEmpty, 0, WalkTold{ .mFrame = frame++ }, ring);
                    scene.placements().advance();
                } while (walked.mMeshesAdded > 0);
                ASSERT_EQ(ring.getHeldCellCount(), sPreparedCells);

                // As `WorldMirror::detach` stops it: from a destructor the throw unwinds through.
                class Detaches
                {
                public:
                    Detaches(CellStreamer& stopped, std::size_t& held)
                        : mRing(stopped)
                        , mHeld(held)
                    {
                    }

                    Detaches(const Detaches&) = delete;
                    Detaches& operator=(const Detaches&) = delete;

                    ~Detaches()
                    {
                        mRing.stop();
                        mHeld = mRing.getHeldCellCount();
                    }

                private:
                    CellStreamer& mRing;
                    std::size_t& mHeld;
                };
                const Detaches detached(ring, heldAtStop);
                throw std::runtime_error("a frame threw");
            }
            catch (const std::runtime_error& thrown)
            {
                EXPECT_STREQ(thrown.what(), "a frame threw");
            }
            EXPECT_EQ(heldAtStop, sPreparedCells);
        }

        /// A reference stands where the game would stand its clone, on the mesh every copy shares;
        /// what the active grid holds is left to the game; every cell of the reach stands its
        /// ground on a row of the ring's own; and a second walk adds nothing.
        TEST_F(RtxCellStreamerTest, referencesStandWhereTheGameWouldStandThemOnOneMeshEach)
        {
            const Placed tree{ .mCell = osg::Vec2i(3, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.25f * sCellSize, 100.0f),
                .mRotation = osg::Vec3f(0.1f, 0.2f, 1.5f),
                .mScale = 2.0f };
            const Placed anotherTree{ .mCell = osg::Vec2i(3, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 2, 0 },
                .mPosition = osg::Vec3f(3.2f * sCellSize, 0.75f * sCellSize, 50.0f) };
            const Placed fern{ .mCell = osg::Vec2i(0, 3),
                .mModel = "fern.nif",
                .mRefNum = ESM::RefNum{ 3, 0 },
                .mPosition = osg::Vec3f(0.5f * sCellSize, 3.5f * sCellSize, 0.0f) };
            const Placed atHome{ .mCell = osg::Vec2i(0, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 4, 0 },
                .mPosition = osg::Vec3f(0.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            const Placed beyond{ .mCell = osg::Vec2i(7, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 5, 0 },
                .mPosition = osg::Vec3f(7.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            mStorage.mPlaced = { tree, anotherTree, fern, atHome, beyond };

            start();

            const ExtractionStats first = fill();
            EXPECT_EQ(first.mDistantStatics, 3u)
                << "two trees and a fern; the active grid's is the game's and the far one is past the reach";
            EXPECT_EQ(first.mGroundCells, sPlacedCells)
                << "every cell of the reach's ground, the active grid's included";
            EXPECT_EQ(first.mInstances, 3u + sPlacedCells);
            EXPECT_EQ(placed(), 3u + sPlacedCells);
            EXPECT_EQ(first.mMeshesAdded, 2u + sPreparedCells)
                << "one mesh for the tree however many stand, one for the fern, and one a cell of ground";
            EXPECT_EQ(first.mMaterialsAdded, 2u + sPreparedCells);
            EXPECT_EQ(mRing.getHeldCellCount(), sPreparedCells);
            EXPECT_EQ(first.mGroundcover, 0u);
            EXPECT_EQ(mRing.getHeldGrassCount(), 0u) << "a world with no groundcover holds none";
            EXPECT_EQ(first.mPreprocessed.mOffFrame.at(ContentPassId::Shape).mAsked, 2u)
                << "the tree and the fern shaped once each, on the reader's thread, however many stand";
            EXPECT_EQ(mContext.mContent.mPreprocessor.takeStats().at(ContentPassId::Shape).mAsked, 0u)
                << "the frame adopts what the reader shaped";

            // **The ground stands where the storage put it**: cell (3, 0)'s placement is translated
            // to the cell's centre, and its mesh's first vertex is the storage's own south-western
            // corner. Its two layers, outside the active grid, ask for a composite every hit reads;
            // the eye's own cell asks for one only its bounces read, and the eye reads its stack.
            const std::optional<MeshInstance> far = groundOf(osg::Vec2i(3, 0));
            ASSERT_TRUE(far.has_value());
            EXPECT_EQ(mScene.meshes().getArrival(far->mMesh).mPositions[0], FakeLand::positionAt(0, 0));
            EXPECT_EQ(mScene.meshes().getArrival(far->mMesh).mPositions.size(),
                static_cast<std::size_t>(FakeLand::sVerts) * FakeLand::sVerts);
            {
                const Material& material = mScene.materials().getRows()[far->mMaterial];
                EXPECT_EQ(material.mKind, MaterialKind::Terrain);
                EXPECT_EQ(material.mLayers.mCount, 2u);
                EXPECT_EQ(material.mFlatten, GroundFlattening::Every);

                // The rock's maps: its normal map in a slot of its own, tiled and read as data, and
                // its `_diffusespec` authored, its alpha a roughness.
                const std::span<const MaterialLayer> layers = material.mLayers.in(mScene.materials().getLayers());
                EXPECT_EQ(layers[0].mNormal, Shaders::NO_TEXTURE);
                EXPECT_EQ(layers[0].mFlags, 0u);
                ASSERT_NE(layers[1].mNormal, Shaders::NO_TEXTURE);
                const TextureRow& normal = mScene.textures().getRows()[TextureIndex(layers[1].mNormal)];
                EXPECT_EQ(pathOf(normal), "textures/rock_nh.dds");
                EXPECT_EQ(normal.mWrap, TextureWrap::Repeat);
                EXPECT_EQ(normal.mEncoding, TextureEncoding::Normal);

                // Each slot keeps the image the reader opened on its thread, which is what the
                // upload reads: the frame it lands on opens no file.
                EXPECT_EQ(
                    imageOf(normal), mContent.mImages.get(VFS::Path::NormalizedView("textures/rock_nh.dds")).value());
                EXPECT_EQ(imageOf(mScene.textures().getRows()[TextureIndex(layers[1].mDiffuse)]),
                    mContent.mImages.get(VFS::Path::NormalizedView("textures/rock_diffusespec.dds")).value());
                EXPECT_EQ(layers[1].mFlags, Shaders::LAYER_AUTHORED | Shaders::LAYER_PARALLAX);
                EXPECT_TRUE(material.mLayersMapped);
            }
            const std::optional<MeshInstance> home = groundOf(osg::Vec2i(0, 0));
            ASSERT_TRUE(home.has_value());
            EXPECT_EQ(mScene.materials().getRows()[home->mMaterial].mFlatten, GroundFlattening::Undetailed);
            EXPECT_FALSE(groundOf(osg::Vec2i(5, 0)).has_value()) << "prepared a band out, and not placed";

            // The sheet's origin, lifted five units in the template and then stood as the game
            // stands the reference — which one placement of the three lands on. The cells are
            // walked in their own order, so the tree's is not the first placement.
            const osg::Vec3f expected = osg::Vec3f(0.0f, 0.0f, 5.0f) * gameStands(tree);
            std::size_t standing = 0;
            for (const PlacementRow& row : mScene.placements().getRows())
            {
                const osg::Vec3f stood = row.mInstance.mTransform.getTrans().narrowed();
                if ((stood - expected).length() < 0.01f)
                    ++standing;
            }
            EXPECT_EQ(standing, 1u) << "one placement stands where the game would stand the scaled, turned tree";

            // The other tree is neither turned nor scaled, so its sheet stands exactly five over
            // the reference: 50 + 5, by hand.
            const osg::Vec3f untilted = osg::Vec3f(0.0f, 0.0f, 5.0f) * gameStands(anotherTree);
            EXPECT_NEAR(untilted.z(), 55.0f, 0.001f);
            EXPECT_NEAR(untilted.x(), 3.2f * sCellSize, 0.01f);
            standing = 0;
            for (const PlacementRow& row : mScene.placements().getRows())
                if ((row.mInstance.mTransform.getTrans().narrowed() - untilted).length() < 0.01f)
                    ++standing;
            EXPECT_EQ(standing, 1u);

            // **Each stands under the key its reference and part name in every run**, and a ground under its cell's:
            // the slots follow the order the cells were adopted in, which the reader's thread decides.
            for (const PlacementRow& row : mScene.placements().getRows())
            {
                const osg::Vec3f stood = row.mInstance.mTransform.getTrans().narrowed();
                if ((stood - expected).length() < 0.01f)
                    EXPECT_EQ(row.mInstance.mKey, placementKeyOf(PlacementKeyKind::Referenced, { 1u, 0u, 0u }));
                if ((stood - untilted).length() < 0.01f)
                    EXPECT_EQ(row.mInstance.mKey, placementKeyOf(PlacementKeyKind::Referenced, { 2u, 0u, 0u }));
            }
            EXPECT_EQ(far->mKey, placementKeyOf(PlacementKeyKind::Ground, { 3u, 0u }));
            EXPECT_EQ(home->mKey, placementKeyOf(PlacementKeyKind::Ground, { 0u, 0u }));

            // **A steady frame reaches the heap zero times**, which is the rule every loader here
            // keeps: what the ring holds is placed and counted out of buffers it already grew.
            ExtractionStats again{};
            const std::size_t spent = Testing::allocationsIn([&] { again = walk(mWalked++); });
            EXPECT_EQ(spent, 0u) << "a steady walk of the ring reached the heap " << spent << " times";

            EXPECT_EQ(again.mMeshesAdded, 0u) << "a second walk of one frame adds nothing";
            EXPECT_EQ(again.mMaterialsAdded, 0u);
            EXPECT_EQ(again.mMeshesReused, 0u) << "what the ring holds is held, and is not met again to be reused";
            EXPECT_EQ(placed(), 3u + sPlacedCells);

            EXPECT_TRUE(mExtractor.retire().empty()) << "everything the ring holds is held through the sweep";

            // A script disables one tree: the walk after it stands two. Swept between walks, as
            // every frame of the game is.
            mRing.setReferenceEnabled(ESM::RefNum{ 1, 0 }, false);
            walk(2);
            EXPECT_EQ(placed(), 2u + sPlacedCells);
            EXPECT_TRUE(mExtractor.retire().empty()) << "a reference kept out still stands on a mesh the ring holds";
            mRing.setReferenceEnabled(ESM::RefNum{ 1, 0 }, true);
            walk(3);
            EXPECT_EQ(placed(), 3u + sPlacedCells);
            EXPECT_TRUE(mExtractor.retire().empty());

            // The chunks that asked are flattened as the game's queue flattens them, every layer standing, and the
            // rock reflects, so cell (3, 0) is given a gloss beside its composite.
            CompositeQueue composites;
            while (composites.advance(mScene, EveryLayerStands{}) > 0)
            {
            }
            const TextureIndex farAlbedo = mScene.materials().getRows()[far->mMaterial].mDiffuse;
            const TextureIndex farGloss = mScene.materials().getRows()[far->mMaterial].mSpecular;
            EXPECT_NE(farAlbedo, sNoRow);
            EXPECT_NE(farGloss, sNoRow);
            EXPECT_NE(mScene.materials().getRows()[home->mMaterial].mDiffuse, sNoRow)
                << "the eye's own cell was given the composite its bounces read";

            // The active grid moves over cell (3, 0): its eye reads its stack from now on, on the
            // same row and **with the two images its composite was**, which are the stack's sum on
            // either side of the grid's edge; the two trees inside the grid are the game's, and the
            // tree at the eye's own cell — outside the grid now — is the ring's.
            around(osg::Vec4i(2, -1, 5, 2));
            walk(mWalked++);
            EXPECT_EQ(placed(), 2u + sPlacedCells) << "the fern and the tree at home stand outside the grid";
            EXPECT_EQ(mScene.materials().getRows()[far->mMaterial].mFlatten, GroundFlattening::Undetailed);
            EXPECT_EQ(mScene.materials().getRows()[far->mMaterial].mDiffuse, farAlbedo);
            EXPECT_EQ(mScene.materials().getRows()[far->mMaterial].mSpecular, farGloss);
            EXPECT_EQ(mScene.materials().getRows()[home->mMaterial].mFlatten, GroundFlattening::Every)
                << "the eye's own cell, outside the grid now, reads its composite at every hit";
            EXPECT_TRUE(mExtractor.retire().empty());

            // The eye leaves for a cell far away. **The band that left goes on the first walk after
            // the move and the band that arrives comes a cell a walk after it**, so the sweep that
            // follows that one walk is where the meshes nothing stands on go — the two models' and
            // the ground of every cell that left.
            around(osg::Vec3f(20.5f * sCellSize, 20.5f * sCellSize, 0.0f), osg::Vec4i(19, 19, 22, 22));
            walk(mWalked++);

            const Retirement went = mExtractor.retire();
            EXPECT_EQ(went.mMeshes, 2u + sPreparedCells);
            EXPECT_EQ(went.mMaterials, 2u + sPreparedCells);

            fill();
            EXPECT_EQ(placed(), sPlacedCells) << "ground and nothing on it";
            EXPECT_EQ(mRing.getHeldCellCount(), sPreparedCells) << "the prepared disc's cells";
            EXPECT_EQ(mScene.meshes().getLiveCount(), sPreparedCells);

            // The rock there is read as the first band's was, and keeps its normal map.
            const std::optional<MeshInstance> away = groundOf(osg::Vec2i(24, 20));
            ASSERT_TRUE(away.has_value());
            const Material& awayMaterial = mScene.materials().getRows()[away->mMaterial];
            const std::span<const MaterialLayer> awayLayers = awayMaterial.mLayers.in(mScene.materials().getLayers());
            ASSERT_EQ(awayLayers.size(), 2u);
            EXPECT_EQ(awayLayers[1].mFlags, Shaders::LAYER_AUTHORED | Shaders::LAYER_PARALLAX);
            ASSERT_NE(awayLayers[1].mNormal, Shaders::NO_TEXTURE);
            EXPECT_EQ(pathOf(mScene.textures().getRows()[TextureIndex(awayLayers[1].mNormal)]), "textures/rock_nh.dds");
            EXPECT_TRUE(awayMaterial.mLayersMapped);

            // **And the heights it spans**, a grey of 128 throughout, on the material: the one layer with a height.
            EXPECT_EQ(awayMaterial.mRelief, (AlphaRange{ .mLow = 128, .mHigh = 128 }));
        }

        /// **A model the ring stands and the walk meets wears one material**: both key the chain's
        /// state sets that state anything, root first, by the walk's one table (`ChainKeys`), and the
        /// ring's reader starts each chain at the state set every reference stands under
        /// (`CellWorld::mAbove`). Here the root states a material, the tree's root turns culling off
        /// and its sheet paints the bark — three links — and the walk meets them again in the clone
        /// the game stands under the root, and adds no material for it.
        TEST_F(RtxCellStreamerTest, aModelTheRingStandsAndTheWalkMeetsWearsOneMaterial)
        {
            mEmpty->getOrCreateStateSet()->setAttribute(new SceneUtil::Material);
            mContent.mTree->getOrCreateStateSet()->setMode(GL_CULL_FACE, osg::StateAttribute::OFF);
            const Placed tree{ .mCell = osg::Vec2i(3, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            mStorage.mPlaced = { tree };

            start();
            fill();

            const auto treeWorn = [this](const Stander stander) {
                MaterialIndex worn = sNoRow;
                mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                    if (row.mInstance.mStander == stander
                        && mScene.materials().getRows()[row.mInstance.mMaterial].mKind != MaterialKind::Terrain)
                        worn = row.mInstance.mMaterial;
                });
                return worn;
            };
            const MaterialIndex stood = treeWorn(Stander::Ring);
            ASSERT_NE(stood, sNoRow);
            EXPECT_TRUE(mScene.materials().getRows()[stood].mTwoSided) << "the tree's root was not in force";

            // The game's clone, under the root as `MWRender::Objects` stands one, wearing the
            // template's own state sets, which `SceneUtil::CopyOp` shares.
            osg::ref_ptr<osg::Group> cell = new osg::Group;
            osg::ref_ptr<osg::MatrixTransform> clone = new osg::MatrixTransform(gameStands(tree));
            clone->addChild(mContent.mTree);
            cell->addChild(clone);
            mEmpty->addChild(cell);

            const ExtractionStats met = walk(mWalked++);
            EXPECT_EQ(met.mMaterialsAdded, 0u) << "the walk read again a surface the ring adopted";
            EXPECT_EQ(treeWorn(Stander::Walk), stood);

            mEmpty->removeChild(cell);
            walk(mWalked++);
        }

        /// **The frame's walk and the reader's stand each model of a fixed set alike**, one model for each rule a
        /// node is read by where the two must agree, since the rules are written twice, once for the graph a frame
        /// walks and once for the template the reader walks off it: a transform above a part and one above that, a
        /// switch's branch that is on, a flipbook's frame, a level of detail's nearest, a heat haze left out, a
        /// clockwise front and a surface that glows. Each stands three cells out by the ring and, at the same place,
        /// as the clone the game would stand; and the two come to the same placements, one for one: the same mesh
        /// and material rows, the same winding, and the same place within 0.05 of a unit, the walk composing its
        /// place in floats and the ring in doubles.
        TEST_F(RtxCellStreamerTest, theWalkAndTheReaderStandEachModelOfAFixedSetAlike)
        {
            const auto rooted = [](const osg::ref_ptr<osg::Node>& child) {
                osg::ref_ptr<osg::Group> root = new osg::Group;
                root->addChild(child);
                return root;
            };
            {
                osg::ref_ptr<osg::MatrixTransform> scaled = new osg::MatrixTransform(
                    osg::Matrix::scale(2.0, 2.0, 2.0) * osg::Matrix::translate(0.0, 30.0, 0.0));
                scaled->addChild(mContent.makeSheet(100.0f, 9.0f));
                mContent.mMore["meshes/nested.nif"] = rooted(scaled);

                osg::ref_ptr<osg::Switch> branches = new osg::Switch;
                branches->addChild(mContent.makeSheet(110.0f, 1.0f), false);
                branches->addChild(mContent.makeSheet(110.0f, 2.0f), true);
                mContent.mMore["meshes/branch.nif"] = rooted(branches);

                osg::ref_ptr<osg::Sequence> frames = new osg::Sequence;
                frames->addChild(mContent.makeSheet(120.0f, 3.0f));
                frames->addChild(mContent.makeSheet(120.0f, 4.0f));
                frames->setValue(1);
                mContent.mMore["meshes/frames.nif"] = rooted(frames);

                osg::ref_ptr<osg::LOD> levels = new osg::LOD;
                levels->addChild(mContent.makeSheet(130.0f, 6.0f), 100.0f, 1000.0f);
                levels->addChild(mContent.makeSheet(130.0f, 8.0f), 0.0f, 100.0f);
                mContent.mMore["meshes/levels.nif"] = rooted(levels);

                osg::ref_ptr<osg::Group> haze = new osg::Group;
                SceneUtil::setupDistortion(*haze, SceneUtil::DistortionConfig{});
                haze->addChild(mContent.makeSheet(140.0f, 10.0f));
                osg::ref_ptr<osg::Group> hazed = rooted(haze);
                hazed->addChild(mContent.makeSheet(140.0f, 11.0f));
                mContent.mMore["meshes/hazed.nif"] = hazed;
            }

            mContent.mMore["meshes/tree.nif"] = mContent.mTree;
            mContent.mMore["meshes/mirrored.nif"] = mContent.mMirrored;
            mContent.mMore["meshes/ember.nif"] = mContent.mEmber;
            std::uint32_t number = 0;
            for (const auto& [path, model] : mContent.mMore)
            {
                const auto at = static_cast<float>(number);
                mStorage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(3, 0),
                    .mModel = path.c_str() + std::string_view("meshes/").size(),
                    .mRefNum = ESM::RefNum{ ++number, 0 },
                    .mPosition = osg::Vec3f(3.1f * sCellSize + 800.0f * at, 0.5f * sCellSize, 100.0f),
                    .mRotation = osg::Vec3f(0.0f, 0.0f, 0.3f * at),
                    .mScale = 1.0f + 0.25f * at });
            }
            ASSERT_EQ(mStorage.mPlaced.size(), 8u);

            struct Standing
            {
                MeshIndex mMesh;
                MaterialIndex mMaterial;
                bool mClockwise = false;
                osg::Vec3f mAt;
            };
            const auto stoodBy = [this](const Stander stander) {
                std::vector<Standing> stood;
                mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                    if (row.mInstance.mStander == stander
                        && mScene.materials().getRows()[row.mInstance.mMaterial].mKind != MaterialKind::Terrain)
                        stood.push_back(Standing{ .mMesh = row.mInstance.mMesh,
                            .mMaterial = row.mInstance.mMaterial,
                            .mClockwise = row.mInstance.mClockwise,
                            .mAt = row.mInstance.mTransform.getTrans().narrowed() });
                });
                // West to east, as the references were placed, 800 units apart: two sheets of one shape are one mesh,
                // so the mesh alone orders nothing.
                std::ranges::sort(stood, {}, [](const Standing& one) { return one.mAt.x(); });
                return stood;
            };

            start();
            fill();
            const std::vector<Standing> ring = stoodBy(Stander::Ring);
            ASSERT_EQ(ring.size(), mStorage.mPlaced.size())
                << "one part a model: the branch that is on, the frame shown, the "
                   "nearest level, and the sheet no haze is over";
            EXPECT_EQ(std::ranges::count(ring, true, &Standing::mClockwise), 1) << "the mirrored tree alone";

            // The game's clones, each under the transform the game stands its reference at, wearing the template's
            // own nodes.
            osg::ref_ptr<osg::Group> cell = new osg::Group;
            std::size_t placedAt = 0;
            for (const auto& [path, model] : mContent.mMore)
            {
                osg::ref_ptr<osg::MatrixTransform> clone
                    = new osg::MatrixTransform(gameStands(mStorage.mPlaced[placedAt++]));
                clone->addChild(model);
                cell->addChild(clone);
            }
            mEmpty->addChild(cell);
            const ExtractionStats met = walk(mWalked++);
            EXPECT_EQ(met.mMeshesAdded, 0u) << "the walk read a mesh the ring had not";
            EXPECT_EQ(met.mMaterialsAdded, 0u) << "the walk read a surface the ring had not";

            const std::vector<Standing> walked = stoodBy(Stander::Walk);
            ASSERT_EQ(walked.size(), ring.size());
            for (std::size_t at = 0; at < ring.size(); ++at)
            {
                SCOPED_TRACE(at);
                EXPECT_EQ(walked[at].mMesh, ring[at].mMesh);
                EXPECT_EQ(walked[at].mMaterial, ring[at].mMaterial);
                EXPECT_EQ(walked[at].mClockwise, ring[at].mClockwise);
                EXPECT_LT((walked[at].mAt - ring[at].mAt).length(), 0.05f);
            }

            mEmpty->removeChild(cell);
            walk(mWalked++);
        }

        /// **A billboard the ring stands faces the eye the frame's walk turns the graph's to**, on every walk, so a
        /// lantern's glow card faces where it faced once the game loads its cell: a card two cells out, stood turned
        /// and scaled, by the ring and by the game's own clone under the same eye. Turned again where the eye moves and
        /// where the game moves the reference, and at the rotation its file was authored with where the walk was told
        /// no eye, as the walk leaves the graph's.
        ///
        /// Within 0.05 of a unit of each other, where a float's step is 0.002 at the 28,672 units along x the card
        /// stands at: the walk composes its place in floats and the ring in doubles, narrowed once.
        TEST_F(RtxCellStreamerTest, aBillboardTheRingStandsFacesTheEyeTheWalkTurnsTheGraphsTo)
        {
            const Placed glow{ .mCell = osg::Vec2i(3, 0),
                .mModel = "glow.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 100.0f),
                .mRotation = osg::Vec3f(0.1f, 0.2f, 1.5f),
                .mScale = 2.0f };
            mStorage.mPlaced = { glow };

            const auto eyeAt = [&](const osg::Vec3f& at) {
                const osg::Vec3f card = glow.mPosition + osg::Vec3f(0.0f, 0.0f, 120.0f);
                return viewBasisOf(osg::Matrixd::inverse(
                    osg::Matrixd::lookAt(osg::Vec3d(at), osg::Vec3d(card), osg::Vec3d(0.0, 0.0, 1.0))));
            };
            const std::optional<ViewBasis> west = eyeAt(osg::Vec3f(0.5f * sCellSize, 0.5f * sCellSize, 200.0f));
            const std::optional<ViewBasis> north = eyeAt(osg::Vec3f(3.5f * sCellSize, 2.5f * sCellSize, 900.0f));
            ASSERT_TRUE(west.has_value());
            ASSERT_TRUE(north.has_value());

            const auto stoodBy = [this](const Stander stander) {
                std::optional<osg::Matrixf> found;
                mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                    if (row.mInstance.mStander == stander
                        && mScene.materials().getRows()[row.mInstance.mMaterial].mKind != MaterialKind::Terrain)
                        found = SceneOrigin().about(row.mInstance.mTransform);
                });
                return found;
            };
            // The farthest any of the sheet's origin and its two corners along its axes lands from where the other
            // stands it.
            const auto apart = [](const osg::Matrixf& one, const osg::Matrixf& other) {
                float most = 0.0f;
                for (const osg::Vec3f point :
                    { osg::Vec3f(), osg::Vec3f(40.0f, 0.0f, 0.0f), osg::Vec3f(0.0f, 40.0f, 0.0f) })
                    most = std::max(most, (point * one - point * other).length());
                return most;
            };

            mEye = std::optional<ViewBasis>(west);
            start();
            fill();
            const std::optional<osg::Matrixf> ringWest = stoodBy(Stander::Ring);
            ASSERT_TRUE(ringWest.has_value()) << "the ring stands the card two cells out";

            // The game's clone, under the root as `MWRender::Objects` stands one, beside the ring's: what a cell the
            // game loads stands.
            osg::ref_ptr<osg::Group> cell = new osg::Group;
            osg::ref_ptr<osg::MatrixTransform> clone = new osg::MatrixTransform(gameStands(glow));
            clone->addChild(mContent.mGlow);
            cell->addChild(clone);
            mEmpty->addChild(cell);

            walk(mWalked++);
            ASSERT_TRUE(stoodBy(Stander::Walk).has_value());
            EXPECT_EQ(stoodBy(Stander::Ring), ringWest) << "a still eye turns it nowhere";
            EXPECT_LT(apart(*stoodBy(Stander::Ring), *stoodBy(Stander::Walk)), 0.05f) << "from the west";

            mEye = std::optional<ViewBasis>(north);
            walk(mWalked++);
            EXPECT_LT(apart(*stoodBy(Stander::Ring), *stoodBy(Stander::Walk)), 0.05f) << "from the north";
            EXPECT_GT(apart(*stoodBy(Stander::Ring), *ringWest), 10.0f) << "the eye moved and the card did not turn";

            // The game swings the reference a hundred units along y and a quarter round: the card stands turned where
            // it swung to on the walk after the move, and on every walk after that, from either eye.
            const ReferencePlace swung{ .mPosition = glow.mPosition + osg::Vec3f(0.0f, 100.0f, 0.0f),
                .mRotation = osg::Vec3f(0.0f, 0.0f, osg::PI_2f),
                .mScale = 2.0f };
            const osg::Matrixf ringNorth = *stoodBy(Stander::Ring);
            mRing.moveReference(glow.mRefNum, swung, ReferenceStands::InItsCell);
            clone->setMatrix(transformOf(swung));
            walk(mWalked++);
            EXPECT_LT(apart(*stoodBy(Stander::Ring), *stoodBy(Stander::Walk)), 0.05f) << "moved, from the north";
            EXPECT_GT(apart(*stoodBy(Stander::Ring), ringNorth), 10.0f) << "the move did not reach the card";
            mEye = std::optional<ViewBasis>(west);
            walk(mWalked++);
            EXPECT_LT(apart(*stoodBy(Stander::Ring), *stoodBy(Stander::Walk)), 0.05f) << "moved, from the west";

            mEye = std::optional<ViewBasis>(std::nullopt);
            walk(mWalked++);
            EXPECT_LT(apart(*stoodBy(Stander::Ring), *stoodBy(Stander::Walk)), 0.05f) << "with no eye";

            mEmpty->removeChild(cell);
            walk(mWalked++);
        }

        /// **A lamp the ring stands is the kind the game's graph would make it**: one whose model holds nothing drawn
        /// is a lamp with no body (`Shaders::LIGHT_BODILESS`), by the game's own rule for the light it hangs on one
        /// (`SceneUtil::isEmptyOfBody`), or its glow in the air would change on the frame its cell loads. Three lamps
        /// in one cell: `flame`, whose lantern is a sheet; `lit`, whose model no file stands for; and `bare`, whose
        /// model is a group of nothing. Each of every class, as the ring's lamps are.
        TEST_F(RtxCellStreamerTest, aLampTheRingStandsHasNoBodyWhereItsModelHoldsNothingDrawn)
        {
            const osg::Vec3f far(4.5f * sCellSize, 0.5f * sCellSize, 40.0f);
            const osg::Vec3f beside = far + osg::Vec3f(500.0f, 0.0f, 0.0f);
            const osg::Vec3f beyond = far + osg::Vec3f(1000.0f, 0.0f, 0.0f);
            mStorage.mRecords.emplace("bare", describeLamp(0));
            mContent.mMore["meshes/bare"] = new osg::Group;
            mStorage.mLit = {
                Lit{ .mCell = osg::Vec2i(4, 0), .mRecord = "flame", .mRefNum = ESM::RefNum{ 7, 0 }, .mPosition = far },
                Lit{ .mCell = osg::Vec2i(4, 0), .mRecord = "lit", .mRefNum = ESM::RefNum{ 8, 0 }, .mPosition = beside },
                Lit{
                    .mCell = osg::Vec2i(4, 0), .mRecord = "bare", .mRefNum = ESM::RefNum{ 9, 0 }, .mPosition = beyond },
            };
            start();
            fill();

            const auto kindAt = [this](const osg::Vec3f& position) -> std::optional<std::uint32_t> {
                for (const Light& lamp : mScene.lights())
                    if (lamp.mPosition == position)
                        return lamp.mTraits;
                return std::nullopt;
            };
            ASSERT_EQ(mScene.lights().size(), std::size_t{ 3 });
            EXPECT_EQ(kindAt(far + sLanternAnchor),
                std::optional(Shaders::lightTraits(Shaders::LIGHT_LAMP, Shaders::MASK_EVERY_CLASS)));
            EXPECT_EQ(
                kindAt(beside), std::optional(Shaders::lightTraits(Shaders::LIGHT_BODILESS, Shaders::MASK_EVERY_CLASS)))
                << "a lamp of no model";
            EXPECT_EQ(
                kindAt(beyond), std::optional(Shaders::lightTraits(Shaders::LIGHT_BODILESS, Shaders::MASK_EVERY_CLASS)))
                << "a lamp whose model draws nothing";
        }

        /// The lamps of the cells the game has not loaded stand with their cells: outside the active grid only,
        /// because inside it the game's own graph carries them and a lantern must not be counted twice; where the
        /// record casts at all; and as the light the walk would build from the graph's own node at the same hour,
        /// at the model's `AttachLight`, with its model standing as a static does. The frame's clock reaches
        /// them: a flame at one second is not the flame at nought.
        ///
        /// **A fake and not a cell, because the shipped content cannot ask about an unlit lamp.** Every one of the
        /// 1559 exterior cells of `Morrowind.esm`, `Tribunal.esm` and `Bloodmoon.esm` places its lights lit: the
        /// off-default flag is an interior's brazier and a storeroom's torch.
        TEST_F(RtxCellStreamerTest, lampsStandWithTheirCellsOutsideTheGridAndBurnAtTheFramesHour)
        {
            const osg::Vec3f far(4.5f * sCellSize, 0.5f * sCellSize, 40.0f);
            mStorage.mLit = {
                Lit{ .mCell = osg::Vec2i(4, 0), .mRecord = "flame", .mRefNum = ESM::RefNum{ 7, 0 }, .mPosition = far },
                Lit{ .mCell = osg::Vec2i(3, 0), .mRecord = "unlit", .mRefNum = ESM::RefNum{ 8, 0 } },
                Lit{ .mCell = osg::Vec2i(0, 0), .mRecord = "lit", .mRefNum = ESM::RefNum{ 9, 0 } },
                Lit{ .mCell = osg::Vec2i(7, 0), .mRecord = "lit", .mRefNum = ESM::RefNum{ 10, 0 } },
            };
            mAround.mSimulationTime = 0.0;
            start();

            const ExtractionStats filled = fill();
            ASSERT_EQ(mScene.lights().size(), std::size_t{ 1 })
                << "one lamp is in reach, outside the grid and lit: (4, 0). (0, 0) is the game's, (3, 0) is off "
                   "by default and (7, 0) is out of reach";
            EXPECT_EQ(filled.mLights, 1u) << "and the walk's report counts it";
            EXPECT_EQ(filled.mDistantStatics, 1u) << "the lantern's model, the one lamp that has one";

            const osg::Vec3f anchored = far + sLanternAnchor;
            const Light stood = mScene.lights().front();
            EXPECT_EQ(stood.mPosition, anchored) << "through both transforms above the anchor";

            // The light the walk builds from the graph's own node, to the bit: one rule, in
            // `makeLight`, phased by the reference number.
            const std::optional<Light> built = makeLight(mStorage.mRecords.at("flame"), anchored, 0.0, 7).value();
            ASSERT_TRUE(built.has_value());
            EXPECT_EQ(stood.mIntensity, built->mIntensity);
            EXPECT_EQ(stood.mReach, built->mReach);
            EXPECT_EQ(stood.mSourceRadius, built->mSourceRadius);
            EXPECT_EQ(built->mShadowRadius, 6.25f) << "100 / 16";
            EXPECT_EQ(stood.mShadowRadius, 4.0f) << "half the glowing sheet's eight units";

            // **About the scene's origin, on each walk**: the lamp is held where it stands in the world, and from
            // the corner four tiles east of the world's own, 32,768, it stands 4,106 east and half a tile north.
            mScene.clearPlacement();
            mScene.setOrigin(SceneOrigin::nearest(Misc::WorldPosition(4.0 * double{ sCellSize }, 0.0, 0.0)));
            walk(mWalked++);
            ASSERT_EQ(mScene.lights().size(), std::size_t{ 1 });
            EXPECT_EQ(mScene.lights().front().mPosition, osg::Vec3f(4106.0f, 4096.0f, 70.0f));
            EXPECT_EQ(mScene.lights().front().mIntensity, stood.mIntensity) << "the same lamp at the same instant";
            mScene.clearPlacement();
            mScene.setOrigin(SceneOrigin());

            // A second later the flame has moved, because the hour reaches it through the walk.
            mAround.mSimulationTime = 1.0;
            mRing.follow(mAround);
            walk(mWalked++);
            ASSERT_EQ(mScene.lights().size(), std::size_t{ 1 });
            EXPECT_NE(mScene.lights().front().mIntensity, stood.mIntensity) << "a flame that stood still";
            EXPECT_EQ(mScene.lights().front().mIntensity,
                makeLight(mStorage.mRecords.at("flame"), anchored, 1.0, 7).value()->mIntensity);

            // What the game says of the lamp reaches its light as it reaches its model.
            mRing.setReferenceEnabled(ESM::RefNum{ 7, 0 }, false);
            const ExtractionStats disabled = walk(mWalked++);
            EXPECT_EQ(disabled.mLights, 0u) << "a lamp a script disabled";
            EXPECT_EQ(disabled.mDistantStatics, 0u) << "and its model with it";
            mRing.setReferenceEnabled(ESM::RefNum{ 7, 0 }, true);
            EXPECT_EQ(walk(mWalked++).mLights, 1u) << "enabled again";
            mRing.blacklistReference(ESM::RefNum{ 7, 0 });
            EXPECT_EQ(walk(mWalked++).mLights, 0u) << "a lantern the player took";
            mRing.forgetReferences();
            EXPECT_EQ(walk(mWalked++).mLights, 1u) << "a cleared world";

            // The grid grows over the lamp's cell, and the game's graph is what carries it now.
            around(osg::Vec4i(-1, -1, 5, 2));
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 0u) << "nor its model";
            EXPECT_TRUE(mScene.lights().empty()) << "a lamp inside the active grid would be counted twice";

            // And back out again, on the frame the grid leaves it.
            around(osg::Vec4i(-1, -1, 2, 2));
            walk(mWalked++);
            EXPECT_EQ(mScene.lights().size(), std::size_t{ 1 });
        }

        /// **A lamp the game moved before its cell was held stands where the game holds it**, its
        /// light and its model alike: a save keeps where a script swung a street lantern, and the
        /// ring reads the lantern's cell after the load. Turned a quarter about z and moved a
        /// hundred units, the anchor stands at its own length from the lamp, thirty above it, and
        /// not where the content puts it. Moved out of its cell it stands nowhere, and a cleared
        /// world stands it where the content does.
        TEST_F(RtxCellStreamerTest, aLampTheGameMovedStandsWhereTheGameHoldsIt)
        {
            const osg::Vec3f far(4.5f * sCellSize, 0.5f * sCellSize, 40.0f);
            mStorage.mLit = { Lit{
                .mCell = osg::Vec2i(4, 0), .mRecord = "flame", .mRefNum = ESM::RefNum{ 7, 0 }, .mPosition = far } };
            const ReferencePlace swung{ .mPosition = far + osg::Vec3f(0.0f, 100.0f, 0.0f),
                .mRotation = osg::Vec3f(0.0f, 0.0f, osg::PI_2f),
                .mScale = 1.0f };
            // Moved twice before its cell is held, and the second move is the one it stands at: a
            // reference no held cell holds is searched for once, and its cell finds it as it is held.
            mRing.moveReference(ESM::RefNum{ 7, 0 },
                ReferencePlace{ .mPosition = far, .mRotation = {}, .mScale = 2.0f }, ReferenceStands::InItsCell);
            mRing.moveReference(ESM::RefNum{ 7, 0 }, swung, ReferenceStands::InItsCell);
            start();

            const ExtractionStats filled = fill();
            EXPECT_EQ(filled.mLights, 1u);
            EXPECT_EQ(filled.mDistantStatics, 1u) << "the lantern's model";
            ASSERT_EQ(mScene.lights().size(), std::size_t{ 1 });
            const osg::Vec3f stood = mScene.lights().front().mPosition;
            EXPECT_EQ(stood, sLanternAnchor * transformOf(swung)) << "the anchor through the game's transform";
            EXPECT_NEAR((stood - swung.mPosition).length(), sLanternAnchor.length(), 1e-3f);
            EXPECT_NEAR(stood.z(), swung.mPosition.z() + sLanternAnchor.z(), 1e-3f);
            EXPECT_GT((stood - (far + sLanternAnchor)).length(), 50.0f) << "where the content puts it";
            EXPECT_EQ(mScene.lights().front().mShadowRadius, 4.0f) << "half the glowing sheet's eight units";

            // Grown by half where it stands, its shadows open to `4 * 1.5`, under the record's `100 / 16 = 6.25`; and
            // twice as large, to the record's.
            for (const auto& [scale, opens] : { std::pair(1.5f, 6.0f), std::pair(2.0f, 6.25f) })
            {
                mRing.moveReference(ESM::RefNum{ 7, 0 },
                    ReferencePlace{ .mPosition = swung.mPosition, .mRotation = {}, .mScale = scale },
                    ReferenceStands::InItsCell);
                walk(mWalked++);
                ASSERT_EQ(mScene.lights().size(), std::size_t{ 1 });
                EXPECT_FLOAT_EQ(mScene.lights().front().mShadowRadius, opens) << scale;
            }

            mRing.moveReference(ESM::RefNum{ 7, 0 }, swung, ReferenceStands::Away);
            const ExtractionStats away = walk(mWalked++);
            EXPECT_EQ(away.mLights, 0u) << "moved into another cell";
            EXPECT_EQ(away.mDistantStatics, 0u) << "and its model with it";

            // A place that is no number stands it nowhere, refused once however often the game says it, and a place
            // at a number stands it again.
            const ReferencePlace nowhere{ .mPosition = osg::Vec3f(std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f),
                .mRotation = {},
                .mScale = 1.0f };
            mRing.moveReference(ESM::RefNum{ 7, 0 }, nowhere, ReferenceStands::InItsCell);
            mRing.moveReference(ESM::RefNum{ 7, 0 }, nowhere, ReferenceStands::InItsCell);
            const ExtractionStats lost = walk(mWalked++);
            EXPECT_EQ(lost.mLights, 0u);
            EXPECT_EQ(lost.mDistantStatics, 0u);
            EXPECT_EQ(mScene.refusals().count(Refused::Model), 1u);
            mRing.moveReference(ESM::RefNum{ 7, 0 }, swung, ReferenceStands::InItsCell);
            EXPECT_EQ(walk(mWalked++).mLights, 1u);
            ASSERT_EQ(mScene.lights().size(), std::size_t{ 1 });
            EXPECT_EQ(mScene.lights().front().mPosition, sLanternAnchor * transformOf(swung));

            // A place at numbers its anchor passes a float through is a lamp refused, its model left to its place.
            mRing.moveReference(ESM::RefNum{ 7, 0 },
                ReferencePlace{ .mPosition = far, .mRotation = {}, .mScale = std::numeric_limits<float>::max() },
                ReferenceStands::InItsCell);
            EXPECT_EQ(walk(mWalked++).mLights, 0u);
            EXPECT_EQ(mScene.refusals().count(Refused::Lamp), 1u);

            mRing.forgetReferences();
            EXPECT_EQ(walk(mWalked++).mLights, 1u) << "a cleared world";
            ASSERT_EQ(mScene.lights().size(), std::size_t{ 1 });
            EXPECT_EQ(mScene.lights().front().mPosition, far + sLanternAnchor);
        }

        /// **What the reader cannot take is refused where its cell is adopted**, on the frame's
        /// thread, which is the one that reports: a model its walk refused, a reference and a lamp
        /// standing where no number says. The model is walked once however many references name it,
        /// and what else the cell holds stands. A land texture that does not read is not the
        /// reader's to refuse: its layer stands, and the texture table stands it in and refuses it
        /// as it does any texture.
        TEST_F(RtxCellStreamerTest, whatTheReaderCannotTakeIsRefusedWhereItsCellIsAdopted)
        {
            mContent.mImages.lose("textures/rock_diffusespec.dds");

            const osg::Vec3f inCell(3.5f * sCellSize, 1.5f * sCellSize, 0.0f);
            mStorage.mPlaced = {
                Placed{ .mCell = osg::Vec2i(3, 1),
                    .mModel = "broken.nif",
                    .mRefNum = ESM::RefNum{ 1, 0 },
                    .mPosition = inCell },
                Placed{ .mCell = osg::Vec2i(3, 1),
                    .mModel = "broken.nif",
                    .mRefNum = ESM::RefNum{ 2, 0 },
                    .mPosition = inCell },
                Placed{ .mCell = osg::Vec2i(3, 1),
                    .mModel = "tree.nif",
                    .mRefNum = ESM::RefNum{ 3, 0 },
                    .mPosition = inCell },
                Placed{ .mCell = osg::Vec2i(3, 1),
                    .mModel = "tree.nif",
                    .mRefNum = ESM::RefNum{ 6, 0 },
                    .mPosition = osg::Vec3f(inCell.x(), std::numeric_limits<float>::quiet_NaN(), 0.0f) },
            };
            const float nowhere = std::numeric_limits<float>::quiet_NaN();
            mStorage.mLit = {
                Lit{ .mCell = osg::Vec2i(3, 1),
                    .mRecord = "lit",
                    .mRefNum = ESM::RefNum{ 4, 0 },
                    .mPosition = osg::Vec3f(nowhere, nowhere, nowhere) },
                Lit{ .mCell = osg::Vec2i(3, 1), .mRecord = "lit", .mRefNum = ESM::RefNum{ 5, 0 }, .mPosition = inCell },
            };
            start();

            const ExtractionStats filled = fill();
            // The lamp at no number is a reference of its model too, refused by its path before the model is asked for.
            EXPECT_EQ(mScene.refusals().count(Refused::Model), 3u)
                << "the broken model, the tree at no number and the lamp's model at none";
            EXPECT_EQ(mScene.refusals().count(Refused::Lamp), 1u);
            EXPECT_EQ(mContent.mBrokenAsked, 1u) << "a refused model walked again for its second reference";

            EXPECT_EQ(filled.mDistantStatics, 1u) << "the tree beside the broken models stands";
            ASSERT_EQ(mScene.lights().size(), std::size_t{ 1 }) << "and the lamp beside the refused one burns";
            EXPECT_EQ(mScene.lights().front().mPosition, inCell);

            const TextureIndex lost
                = Testing::findFile(mScene.textures(), VFS::Path::Normalized("textures/rock_diffusespec.dds"));
            ASSERT_NE(lost, sNoRow) << "a layer whose image does not read was dropped rather than stood in for";
            EXPECT_EQ(imageOf(mScene.textures().getRows()[lost]), nullptr)
                << "the slot the upload stands in keeps no image";
        }

        /// The paging's size rule, per reference: a radius under the threshold at the eye's distance
        /// to the cell is not stood, and the threshold is the eye's and not the chunk's. A model
        /// that glows is never thinned, however small, and nor is a lamp whose light stands, one that
        /// takes light away among them.
        TEST_F(RtxCellStreamerTest, theSizeRuleIsTheEyesDistanceTimesTheSetting)
        {
            const Placed tree{ .mCell = osg::Vec2i(3, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            const Placed fern{ .mCell = osg::Vec2i(3, 0),
                .mModel = "fern.nif",
                .mRefNum = ESM::RefNum{ 2, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            const Placed ember{ .mCell = osg::Vec2i(3, 0),
                .mModel = "ember.nif",
                .mRefNum = ESM::RefNum{ 3, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            mStorage.mPlaced = { tree, fern, ember };
            const osg::Vec3f lampAt(3.5f * sCellSize, 0.5f * sCellSize, 40.0f);
            mStorage.mLit = {
                Lit{ .mCell = osg::Vec2i(3, 0),
                    .mRecord = "flame",
                    .mRefNum = ESM::RefNum{ 4, 0 },
                    .mPosition = lampAt },
                Lit{ .mCell = osg::Vec2i(3, 0), .mRecord = "dark", .mRefNum = ESM::RefNum{ 5, 0 }, .mPosition = lampAt }
            };

            // The eye stands half a cell in, so cell 3 begins two and a half cells away: 20480
            // units, and a hundredth of that is 204.8. The tree's sheet reaches 300 * sqrt(2), and
            // the fern's, the ember's and each lantern's 20 * sqrt(2).
            mRing.setMinSize(0.01f);
            start();

            EXPECT_EQ(fill().mDistantStatics, 4u) << "the tree clears 204.8, the ember glows and the two lamps' "
                                                     "lights stand; the fern does not";

            // Nearer, the fern clears too: at a hundredth of 8192 the threshold is 81.92, and the
            // fern's 28.28 still does not — so the threshold is lowered instead.
            mRing.setMinSize(0.001f);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 5u) << "at 20.48 all five clear";

            // A threshold of 20480 thins even the tree.
            mRing.setMinSize(1.0f);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 3u) << "the ember and the two lamps alone";

            // **Of the three, the flame's lantern alone is a lamp body**: the ember glows with no lamp
            // to carry its light, and the dark lamp's lantern stands with a lamp that takes light.
            std::uint32_t bodies = 0;
            mScene.placements().forEachPlaced(
                [&](PlacementIndex, const PlacementRow& row) { bodies += row.mInstance.mLampBody ? 1 : 0; });
            EXPECT_EQ(bodies, 1u);
        }

        /// **A held cell asks each material it holds at the footprint its distance makes of it**, the band one nearer
        /// than its own (`CellPlacer::askByDistance`). The panel's footprint is -9 (`FewContent::mPanel`), its radius
        /// 256√2 = 362.04 how far it reaches past cell 3's square. The eye half a cell in stands 2.5 cells from that
        /// square: 20480 - 362.04 = 20117.96 units, 2.46 cells, in the band from 2 to 4, so the ring asks at the near
        /// edge of the band before it, one cell, 8192 units. A pixel opening by 2^-10 is 8 units wide there, a level
        /// of 3: the material is asked at -9 + 3 = -6, step 26. Opened by 2^-9, step 27; by nought, the finest, step 0.
        /// The eye a cell nearer stands 1.46 cells off, the band from 1 to 2, asked at half a cell: step 25.
        TEST_F(RtxCellStreamerTest, aHeldCellAsksItsMaterialsAtTheFootprintItsDistanceMakes)
        {
            mStorage.mPlaced = { Placed{ .mCell = osg::Vec2i(3, 0),
                .mModel = "panel.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 0.0f) } };
            mAround.mSight = Rtx::Sight{ .mSpreadAngle = 1.0f / 1024.0f, .mLevelBias = 0.0f };
            start();
            fill();

            // The panel's placement, a mesh of four vertices among the cells' grounds.
            const auto askedAt = [&]() -> std::optional<std::uint8_t> {
                std::optional<std::uint8_t> asked;
                mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                    if (row.mInstance.mStander == Stander::Ring
                        && mScene.meshes().getRows()[row.mInstance.mMesh].mVertices.mCount == 4)
                        asked = mScene.materials().getAsks(row.mInstance.mMaterial).finest();
                });
                return asked;
            };
            EXPECT_EQ(askedAt(), 26u);

            mAround.mSight.mSpreadAngle = 1.0f / 512.0f;
            walk(mWalked++);
            EXPECT_EQ(askedAt(), 27u) << "a pixel twice as wide, a level coarser";

            mAround.mSight.mSpreadAngle = 0.0f;
            walk(mWalked++);
            EXPECT_EQ(askedAt(), 0u) << "a cone of no width asks the finest";

            mAround.mSight.mSpreadAngle = 1.0f / 1024.0f;
            mAround.mEye = osg::Vec3f(1.5f * sCellSize, 0.5f * sCellSize, 0.0f);
            walk(mWalked++);
            EXPECT_EQ(askedAt(), 25u) << "a band nearer, a level finer";
            // **A predicted centre asks as an eye does**: one at the panel's own cell asks its finest, and the ground
            // of a cell in that band alone is held `Hidden`; gone, the eye's distance asks again.
            const PredictedBands::Slot slot = mRing.getPredictedBands().open();
            mRing.getPredictedBands().place(slot, osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 0.0f));
            walk(mWalked++);
            EXPECT_EQ(askedAt(), 0u) << "the cell the prediction stands in";
            mRing.getPredictedBands().close(slot);
            walk(mWalked++);
            EXPECT_EQ(askedAt(), 25u);
        }

        /// **A static the ring stands shows the face its model's state stack fronts**, as the frame's walk stands it
        /// once its cell loads (`RtxSceneExtractorTest.aClockwiseFrontIsThePlacementsAndNotTheSharedMaterials`): of a
        /// tree and the same sheet under a clockwise front, the second alone is clockwise.

        TEST_F(RtxCellStreamerTest, aStaticStandsUnderTheWindingItsModelStates)
        {
            const osg::Vec3f at(3.5f * sCellSize, 0.5f * sCellSize, 0.0f);
            mStorage.mPlaced = {
                Placed{
                    .mCell = osg::Vec2i(3, 0), .mModel = "tree.nif", .mRefNum = ESM::RefNum{ 1, 0 }, .mPosition = at },
                Placed{ .mCell = osg::Vec2i(3, 0),
                    .mModel = "mirrored.nif",
                    .mRefNum = ESM::RefNum{ 2, 0 },
                    .mPosition = at },
            };
            start();
            ASSERT_EQ(fill().mDistantStatics, 2u);

            std::size_t clockwise = 0;
            mScene.placements().forEachPlaced(
                [&](PlacementIndex, const PlacementRow& row) { clockwise += row.mInstance.mClockwise ? 1 : 0; });
            EXPECT_EQ(clockwise, 1u) << "the mirrored sheet, and neither the tree nor a cell's ground";
        }

        /// **A reference scaled per axis stands so, and the size rule reads its largest axis**, as the paging scales
        /// a tree by its model's scale beside its own. A tree at scale 1 with a model scale of (1, 2, 4) stands its
        /// sheet's lift of five at 1000 + 5 · 4 = 1020, its axes two and four times longer along y and z. Its radius
        /// is 424.26 · 4 = 1697.1, which a threshold of 1000 admits where one of x's 424.3 would not (the eye half a
        /// cell in, cell 3 two and a half cells away, as in the size rule's own test).
        TEST_F(RtxCellStreamerTest, aReferenceScaledPerAxisStandsSoAndIsSizedByItsLargestAxis)
        {
            const Placed tree{ .mCell = osg::Vec2i(3, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 1000.0f),
                .mModelScale = osg::Vec3f(1.0f, 2.0f, 4.0f) };
            mStorage.mPlaced = { tree };
            mRing.setMinSize(1000.0f / (2.5f * sCellSize));
            start();

            ASSERT_EQ(fill().mDistantStatics, 1u) << "admitted by its largest axis";

            std::vector<osg::Matrixf> lifted;
            mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                if (row.mInstance.mTransform.getTrans().z() > 50.0f)
                    lifted.push_back(SceneOrigin().about(row.mInstance.mTransform));
            });
            ASSERT_EQ(lifted.size(), 1u);
            EXPECT_LT((lifted[0].getTrans() - osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 1020.0f)).length(), 0.01f);
            EXPECT_LT((osg::Vec3f(lifted[0].getScale()) - osg::Vec3f(1.0f, 2.0f, 4.0f)).length(), 0.001f);
            EXPECT_LT((osg::Vec3f(0.0f, 0.0f, 5.0f) * gameStands(tree) - lifted[0].getTrans()).length(), 0.01f)
                << "where the game stands it";
        }

        /// What the size rule admits is a prefix of the cell's placements, largest first, and a
        /// walk touches only what crossed the prefix's end since the last one. A disabled
        /// reference leaves and returns the moment the script says so, one disabled before its
        /// cell is held arrives that way, and a cleared world forgets them all.
        ///
        /// Five trees of one sheet at scales five to one, so their radii are 424.26 times each —
        /// 2121.3, 1697.1, 1272.8, 848.5 and 424.3. The eye stands half a cell in and cell 3 begins
        /// two and a half cells away, 20480 units, so a setting of `t / 20480` is a threshold of
        /// `t`: 1000 admits three, 600 admits four, 400 all five.
        TEST_F(RtxCellStreamerTest, theSizeRuleAdmitsAPrefixAndAToggleLandsAtOnce)
        {
            constexpr float sDistance = 2.5f * sCellSize;

            for (std::uint32_t scale = 5; scale >= 1; --scale)
                mStorage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(3, 0),
                    .mModel = "tree.nif",
                    .mRefNum = ESM::RefNum{ scale, 0 },
                    .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 100.0f * static_cast<float>(scale)),
                    .mScale = static_cast<float>(scale) });
            const Placed elsewhere{ .mCell = osg::Vec2i(3, 1),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 6, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 1.5f * sCellSize, 0.0f),
                .mScale = 5.0f };
            mStorage.mPlaced.push_back(elsewhere);

            // Every placed slot's height, which names the tree standing in it: the template's lift
            // of five is scaled with the reference, so a tree at scale `s` stands at `105 s`.
            const auto standing = [this] {
                std::vector<std::pair<std::size_t, float>> slots;
                mScene.placements().forEachPlaced([&](PlacementIndex slot, const PlacementRow& row) {
                    slots.emplace_back(slot.at(), static_cast<float>(row.mInstance.mTransform.getTrans().z()));
                });
                return slots;
            };
            const auto heights = [](const std::vector<std::pair<std::size_t, float>>& slots) {
                std::vector<float> lifted;
                for (const auto& [slot, height] : slots)
                    if (height > 50.0f)
                        lifted.push_back(height);
                std::sort(lifted.begin(), lifted.end());
                return lifted;
            };
            const auto trees = [](std::initializer_list<std::int32_t> scales) {
                std::vector<float> lifted;
                for (const std::int32_t scale : scales)
                    lifted.push_back(105.0f * static_cast<float>(scale));
                return lifted;
            };
            // Whether every slot of `before` still stands with the same tree in it.
            const auto keeps = [](const std::vector<std::pair<std::size_t, float>>& before,
                                   const std::vector<std::pair<std::size_t, float>>& after) {
                return std::all_of(before.begin(), before.end(),
                    [&](const auto& was) { return std::find(after.begin(), after.end(), was) != after.end(); });
            };

            mRing.setReferenceEnabled(ESM::RefNum{ 6, 0 }, false);
            mRing.setMinSize(1000.0f / sDistance);
            start();

            EXPECT_EQ(fill().mDistantStatics, 3u)
                << "the three largest, and the disabled one in the next cell arrived out";
            const auto three = standing();
            EXPECT_EQ(heights(three), trees({ 3, 4, 5 }));

            // **What the ring holds against what stands, by distance**: both cells three from the eye's, their six
            // trees one mesh, three of them standing; nothing held nearer or further.
            const RingStanding held = mRing.countStanding();
            const RingDistance& third = held.mByDistance[3];
            EXPECT_EQ(third.mPlacements, 6u);
            EXPECT_EQ(third.mPlacementsStanding, 3u);
            EXPECT_EQ(third.mMeshes, 1u) << "one sheet scaled six ways";
            EXPECT_EQ(third.mMeshesStanding, 1u);
            EXPECT_GT(third.mVertices, 0u);
            EXPECT_EQ(third.mVerticesStanding, third.mVertices);
            for (std::size_t distance = 0; distance < sRingDistances; ++distance)
                if (distance != 3)
                    EXPECT_EQ(held.mByDistance[distance].mPlacements, 0u) << distance;

            // **A threshold that stays between the third tree's radius and the fourth's moves nothing**, at either
            // end of the two: 1272.8 clears 1200, and 848.5 does not clear 900. One past either end is searched for:
            // 300 admits all five, 2000 the largest alone, 2200 none, and 1000 the three again, in the slots the
            // free list hands back.
            for (const float inside : { 1200.0f, 900.0f, 1000.0f })
            {
                mRing.setMinSize(inside / sDistance);
                EXPECT_EQ(walk(mWalked++).mDistantStatics, 3u) << inside;
                EXPECT_EQ(standing(), three) << inside;
            }
            mRing.setMinSize(300.0f / sDistance);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 5u);
            EXPECT_EQ(heights(standing()), trees({ 1, 2, 3, 4, 5 }));
            mRing.setMinSize(2000.0f / sDistance);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 1u);
            EXPECT_EQ(heights(standing()), trees({ 5 }));
            mRing.setMinSize(2200.0f / sDistance);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 0u);
            mRing.setMinSize(1000.0f / sDistance);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 3u);
            EXPECT_EQ(standing(), three) << "the lowest free slots, which are the ones the three stood in";

            mRing.setMinSize(600.0f / sDistance);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 4u) << "the fourth clears 600";
            const auto four = standing();
            EXPECT_TRUE(keeps(three, four)) << "one add and no drop: the three stand where they stood";
            EXPECT_EQ(heights(four), trees({ 2, 3, 4, 5 }));

            mRing.setMinSize(1000.0f / sDistance);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 3u);
            EXPECT_TRUE(keeps(three, standing())) << "one drop and no add";

            // A script disables the tree at scale four, inside the prefix: gone before any walk.
            mRing.setReferenceEnabled(ESM::RefNum{ 4, 0 }, false);
            EXPECT_EQ(heights(standing()), trees({ 3, 5 }));
            mRing.setReferenceEnabled(ESM::RefNum{ 4, 0 }, true);
            EXPECT_EQ(heights(standing()), trees({ 3, 4, 5 }));

            // And the tree at scale one, outside it: nothing changes now, and when the threshold
            // falls to admit all five it is the one still kept out.
            mRing.setReferenceEnabled(ESM::RefNum{ 1, 0 }, false);
            EXPECT_EQ(heights(standing()), trees({ 3, 4, 5 }));
            mRing.setMinSize(400.0f / sDistance);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 4u) << "four of five, the disabled one skipped";
            EXPECT_EQ(heights(standing()), trees({ 2, 3, 4, 5 }));
            EXPECT_EQ(mRing.countStanding().mByDistance[3].mPlacementsStanding, 4u) << "the disabled two held, unstood";
            mRing.setReferenceEnabled(ESM::RefNum{ 1, 0 }, true);
            EXPECT_EQ(heights(standing()), trees({ 1, 2, 3, 4, 5 })) << "enabled inside the prefix, at once";
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 5u) << "and the walk keeps it";

            // The tree in the next cell was disabled before its cell was held; enabled, it stands.
            mRing.setReferenceEnabled(ESM::RefNum{ 6, 0 }, true);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 6u);

            // The game deleted the tree at scale three, so it is blacklisted: down at once, and a
            // script's word does not raise it.
            mRing.blacklistReference(ESM::RefNum{ 3, 0 });
            EXPECT_EQ(heights(standing()), trees({ 1, 2, 4, 5 }));
            mRing.setReferenceEnabled(ESM::RefNum{ 3, 0 }, true);
            EXPECT_EQ(heights(standing()), trees({ 1, 2, 4, 5 })) << "enabled, and still blacklisted";
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 5u) << "and the walk keeps it down";

            // The game lifts the tree at scale four inside its cell, as a script swings a street
            // lantern: it stands where the game holds it, at once and on the walk after, the
            // template's lift scaled on top, `1000 + 5 * 4`.
            const osg::Vec3f lifted(3.5f * sCellSize, 0.5f * sCellSize, 1000.0f);
            mRing.moveReference(ESM::RefNum{ 4, 0 },
                ReferencePlace{ .mPosition = lifted, .mRotation = {}, .mScale = 4.0f }, ReferenceStands::InItsCell);
            EXPECT_EQ(heights(standing()), (std::vector<float>{ 105.0f, 210.0f, 525.0f, 1020.0f }));
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 5u) << "moved, and still standing";
            EXPECT_EQ(heights(standing()), (std::vector<float>{ 105.0f, 210.0f, 525.0f, 1020.0f }));

            // Into the next cell, which the game shows once it loads it: the ring stands it nowhere.
            mRing.moveReference(ESM::RefNum{ 4, 0 },
                ReferencePlace{
                    .mPosition = lifted + osg::Vec3f(sCellSize, 0.0f, 0.0f), .mRotation = {}, .mScale = 4.0f },
                ReferenceStands::Away);
            EXPECT_EQ(heights(standing()), trees({ 1, 2, 5 }));

            // The world is cleared: what two scripts kept out and what the game blacklisted or moved
            // stand again at once, where the content places them, and the walk keeps it — a list
            // carried into the next game would be the first game's holes in the second one's
            // distance.
            mRing.setReferenceEnabled(ESM::RefNum{ 2, 0 }, false);
            mRing.setReferenceEnabled(ESM::RefNum{ 6, 0 }, false);
            EXPECT_EQ(heights(standing()), trees({ 1, 5 }));
            mRing.forgetReferences();
            EXPECT_EQ(heights(standing()), trees({ 1, 2, 3, 4, 5 }));
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 6u);
        }

        /// **A gate is the game's answer for the references behind it, over a script's word.** Three
        /// trees in cell 3 at scales three to one — lifted `105 s`, so 315, 210 and 105 — the first
        /// two behind gate 0 with a lamp that has no model, and a fourth behind gate 1 in cell
        /// (3, 1), whose gate closes before its cell is held. A gate never told keeps its trees and
        /// the lamp's light down; open, they stand whatever a script said of one; undecided, each
        /// stands by the script's word as an ungated tree does; closed, none does. The blacklist
        /// wins over an open gate, and a cleared world keeps the gates, which the game tells again
        /// anyway. Once the grid covers both cells, every reference behind a gate that decided has
        /// its verdict, the lamp's among them.
        TEST_F(RtxCellStreamerTest, aGateDecidesItsReferencesInTheDistanceOverAScriptsWord)
        {
            for (std::uint32_t scale = 3; scale >= 1; --scale)
                mStorage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(3, 0),
                    .mModel = "tree.nif",
                    .mRefNum = ESM::RefNum{ scale, 0 },
                    .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 100.0f * static_cast<float>(scale)),
                    .mScale = static_cast<float>(scale),
                    .mGate = scale >= 2 ? 0u : Terrain::sNoGate });
            mStorage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(3, 1),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 4, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 1.5f * sCellSize, 400.0f),
                .mScale = 4.0f,
                .mGate = 1 });
            mStorage.mLit.push_back(Lit{ .mCell = osg::Vec2i(3, 0),
                .mRecord = "lit",
                .mRefNum = ESM::RefNum{ 5, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 40.0f),
                .mGate = 0 });
            const auto lit = [this] { return walk(mWalked++).mLights; };

            const std::vector<float> none = { 105.0f };
            const std::vector<float> all = { 105.0f, 210.0f, 315.0f };

            mRing.setGate(1, Terrain::GateState::Closed);
            start();
            EXPECT_EQ(fill().mLights, 0u) << "the lamp behind gate 0 is dark";
            EXPECT_EQ(lifted(), none) << "gate 0 was never told, and gate 1 closed before its cell arrived";

            mRing.setGate(0, Terrain::GateState::Open);
            EXPECT_EQ(lifted(), all) << "open, at once";
            mRing.setReferenceEnabled(ESM::RefNum{ 3, 0 }, false);
            mRing.setReferenceEnabled(ESM::RefNum{ 5, 0 }, false);
            EXPECT_EQ(lifted(), all) << "a script's word under an open gate is one the gate moved past";
            EXPECT_EQ(lit(), 1u) << "the lamp's too";

            mRing.setGate(0, Terrain::GateState::Undecided);
            EXPECT_EQ(lifted(), (std::vector<float>{ 105.0f, 210.0f })) << "undecided: the script's word stands";
            EXPECT_EQ(lit(), 0u) << "the lamp's too";

            mRing.setGate(0, Terrain::GateState::Closed);
            EXPECT_EQ(lifted(), none);

            mRing.blacklistReference(ESM::RefNum{ 2, 0 });
            mRing.blacklistReference(ESM::RefNum{ 5, 0 });
            mRing.setGate(0, Terrain::GateState::Open);
            EXPECT_EQ(lifted(), (std::vector<float>{ 105.0f, 315.0f })) << "the blacklist wins over an open gate";
            EXPECT_EQ(lit(), 0u) << "over the lamp's too";

            mRing.forgetReferences();
            EXPECT_EQ(lifted(), all) << "a cleared world forgets the blacklist and keeps the gate";
            const ExtractionStats cleared = walk(mWalked++);
            EXPECT_EQ(cleared.mDistantStatics, 3u) << "and the walk keeps what the gates say";
            EXPECT_EQ(cleared.mLights, 1u) << "the lamp's with them";

            mRing.setGate(1, Terrain::GateState::Open);
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 4u) << "the tree in the next cell stands once its gate opens";

            around(osg::Vec4i(-1, -1, 4, 2));
            std::vector<GateVerdict> verdicts;
            mRing.collectGateVerdicts(verdicts);
            std::vector<std::uint32_t> judged;
            for (const GateVerdict& verdict : verdicts)
            {
                EXPECT_TRUE(verdict.mStands) << verdict.mRefNum.mIndex << ": both gates are open";
                judged.push_back(verdict.mRefNum.mIndex);
            }
            EXPECT_EQ(judged, (std::vector<std::uint32_t>{ 2, 3, 5, 4 }))
                << "cell (3, 0)'s two trees and its lamp, then cell (3, 1)'s tree, once each";
        }

        /// A window in cell 3 at a height of 100, whose day sheet stands at 105 and night sheet at
        /// 107, beside a tree at 200, which stands at 205 in every mode. A cell arriving at night
        /// stands the night's sheet; each mode after it moves the sheet on the next follow, before
        /// any walk: the day's at dawn, the day's again in a mode past the switch's two children,
        /// which `DayNightCallback` answers with the first, and the night's where the game drives
        /// no switch, because the file opens on it.
        TEST_F(RtxCellStreamerTest, aDayNightSwitchStandsTheBranchOfTheWorldsMode)
        {
            mStorage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(3, 0),
                .mModel = "window.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 100.0f) });
            mStorage.mPlaced.push_back(Placed{ .mCell = osg::Vec2i(3, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 2, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.25f * sCellSize, 200.0f) });

            const std::vector<float> day = { 105.0f, 205.0f };
            const std::vector<float> night = { 107.0f, 205.0f };

            mAround.mNightDay = NightDayMode::ExteriorNight;
            start();
            fill();
            EXPECT_EQ(lifted(), night) << "a cell that arrives at night";

            for (const auto& [mode, stands] :
                { std::pair{ NightDayMode::Default, day }, std::pair{ NightDayMode::InteriorDay, day },
                    std::pair{ NightDayMode::Authored, night }, std::pair{ NightDayMode::ExteriorNight, night } })
            {
                mAround.mNightDay = mode;
                mRing.follow(mAround);
                EXPECT_EQ(lifted(), stands) << static_cast<std::int32_t>(mode) << ": at once";
                EXPECT_EQ(walk(mWalked++).mDistantStatics, 2u)
                    << static_cast<std::int32_t>(mode) << ": one sheet and the tree";
                EXPECT_EQ(lifted(), stands) << static_cast<std::int32_t>(mode) << ": and the walk keeps it";
            }
        }

        /// A model the frame lets go of and a delivered cell names again inside the same settled walk stays lent.
        ///
        /// **The return is stale before it is published.** A settled walk drops the cells that left the band, and
        /// so lets go of their models, before it waits for the cells that entered, and one of those names the
        /// same model. The return written earlier in the walk would have the reader give the model back under
        /// the frame's feet and refill it for the next model.
        TEST_F(RtxCellStreamerTest, aModelNamedAgainByACellDeliveredInsideTheWaitIsNotGivenBack)
        {
            const Placed near{ .mCell = osg::Vec2i(3, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            const Placed far{ .mCell = osg::Vec2i(9, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 2, 0 },
                .mPosition = osg::Vec3f(9.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            mStorage.mPlaced = { near, far };
            start();

            EXPECT_EQ(fill().mDistantStatics, 1u) << "the near tree, on the one mesh the model has";
            const std::size_t meshes = mScene.meshes().getLiveCount();

            // The eye leaves for a cell from which the near tree's cell is out of the band and the
            // far tree's is in it: the walks that follow let the model go and take it up again.
            around(osg::Vec3f(10.5f * sCellSize, 0.5f * sCellSize, 0.0f), osg::Vec4i(9, -1, 12, 2));
            EXPECT_EQ(fill().mDistantStatics, 0u) << "the far tree stands in the active grid now";
            around(osg::Vec4i(11, -1, 14, 2));
            EXPECT_EQ(walk(mWalked++).mDistantStatics, 1u) << "and outside it, on the model the ring kept";

            // The sweep takes the ground of the band that left past what the new eye keeps, and
            // nothing else: the tree's mesh was stamped through, so the scene holds the new band's
            // ground, the cells kept a cell past it, and that one mesh. The old disc and the new
            // share five cells of column 5, which both eyes stand 4.5 cells from: `4.5² + ay² < 5²`
            // holds for a row's `ay` of 0, 0.5 and 1.5, which is `|dy| <= 2`, and fails at 2.5. The
            // new eye keeps five more of the old disc, in column 4, 5.5 cells from it: `5.5² + ay² <
            // 6²` holds for the same rows, and those cells are within five of the old eye.
            EXPECT_EQ(mExtractor.retire().mMeshes, sPreparedCells - 10u);
            EXPECT_EQ(mScene.meshes().getLiveCount(), meshes + 5u) << "one tree mesh, held throughout";

            // Two more walks, so the thread's give-backs of what was returned have run against
            // the reader's own contract — which a model given back while lent breaks loudly.
            walk(mWalked++);
            walk(mWalked++);
            EXPECT_EQ(mScene.placements().getCounts().mPlaced, 1u + sPlacedCells);
        }

        /// Unsettled, the ring adopts one cell a frame as the thread delivers them, and a frame
        /// walked twice adopts once.
        TEST_F(RtxCellStreamerTest, unsettledTheRingAdoptsOneCellAFrame)
        {
            const Placed tree{ .mCell = osg::Vec2i(3, 0),
                .mModel = "tree.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 0.0f) };
            mStorage.mPlaced = { tree };
            mRing.setSettled(false);
            start();

            // A hundred and one cells to prepare, one adopted a frame: the tree stands somewhere
            // inside the first hundred and one frames, and never before its cell arrived. After each
            // frame, which asks the thread for what the ring lacks, the next waits until the thread
            // began the walk of the cell after its own, so it handed over as many as it adopts.
            std::size_t frame = 1;
            std::uint32_t statics = 0;
            for (; frame <= sPreparedCells && statics == 0; ++frame)
            {
                statics = walk(frame).mDistantStatics;
                walk(frame);
                const std::size_t wanted = std::min<std::size_t>(frame + 1, sPreparedCells - 1);
                for (std::size_t begun = mStorage.mCollected.load(); begun <= wanted;
                    begun = mStorage.mCollected.load())
                    mStorage.mCollected.wait(begun);
            }

            EXPECT_EQ(statics, 1u);
            EXPECT_LE(mRing.getHeldCellCount(), frame) << "one cell a frame, and a frame walked twice adopts once";
            EXPECT_EQ(mRing.getHeldCellCount() + mRing.getCellsToStand(), sPreparedCells)
                << "every cell of the band is held or still to stand, settled or not";
        }

        /// **A recycled cell whose new land stands nothing stands no ground.** An ESM4 world leaves a cell with
        /// no land out rather than laying a plane, and the cell that takes a dropped cell's place must not keep
        /// that cell's ground, which stands rows it no longer holds.
        TEST_F(RtxCellStreamerTest, aRecycledCellWhoseLandStandsNothingStandsNoGround)
        {
            mLand.mWithData.clear();
            for (std::int32_t x = -6; x <= 6; ++x)
                for (std::int32_t y = -6; y <= 6; ++y)
                    mLand.mWithData.emplace_back(x, y);
            start(ESM::RefId::stringRefId("tamriel"));

            ExtractionStats stood;
            for (std::size_t walks = 0; walks < std::size_t{ 2 } * sPreparedCells; ++walks)
                stood = walk(mWalked++);
            ASSERT_GT(stood.mGroundCells, 0u);

            // Far from every cell with land: every cell dropped, and every cell adopted in their
            // place stands nothing.
            around(osg::Vec3f(60.5f * sCellSize, 60.5f * sCellSize, 0.0f), osg::Vec4i(59, 59, 62, 62));
            ExtractionStats away;
            for (std::size_t walks = 0; walks < std::size_t{ 2 } * sPreparedCells; ++walks)
                away = walk(mWalked++);

            EXPECT_EQ(away.mGroundCells, 0u) << "a recycled cell stood the ground of the cell it replaced";
            EXPECT_EQ(placed(), 0u);
        }

        /// Settled, a walk adopts the one cell an unsettled walk does and waits for it. **No sleep anywhere here,
        /// and that is the whole claim**: the test above waits on the wall because an unsettled walk that finds
        /// nothing read adopts nothing, while a settled walk waits for the cell it is about to adopt, so the
        /// count after N walks is exactly N and never more, which waiting for the whole band would put at a
        /// hundred cells on one frame.
        TEST_F(RtxCellStreamerTest, settledAWalkWaitsForItsOneCellAndTakesNoMore)
        {
            start();

            for (std::size_t walked = 1; walked <= 20; ++walked)
            {
                walk(mWalked++);
                EXPECT_EQ(mRing.getHeldCellCount(), walked) << "a settled walk adopts one cell and waits for it";
            }

            // And a frame walked twice adopts once, which is the rule both ways.
            const std::size_t held = mRing.getHeldCellCount();
            const std::size_t frame = mWalked++;
            walk(frame);
            walk(frame);
            EXPECT_EQ(mRing.getHeldCellCount(), held + 1);

            // **What is left to stand falls by the cell each walk adopts, and the band is what is
            // held and what is left**: what a stop waits out before it measures. The first walk once
            // nothing is left adopts nothing.
            while (mRing.getCellsToStand() > 0 && mWalked < 1000)
            {
                const std::size_t before = mRing.getHeldCellCount();
                const std::uint32_t left = mRing.getCellsToStand();
                walk(mWalked++);
                EXPECT_EQ(mRing.getHeldCellCount(), before + 1) << "a walk with cells to stand adopted nothing";
                EXPECT_EQ(mRing.getCellsToStand(), left - 1);
                EXPECT_EQ(mRing.getHeldCellCount() + mRing.getCellsToStand(), sPreparedCells);
                // A band asked whole lacks, after each walk, exactly what one cell a frame has not yet stood.
                EXPECT_EQ(mRing.getAdoptionBacklog(), left - 1);
            }
            ASSERT_EQ(mRing.getCellsToStand(), 0u) << "the band never stood whole";
            EXPECT_EQ(mRing.getHeldCellCount(), sPreparedCells);

            walk(mWalked++);
            EXPECT_EQ(mRing.getHeldCellCount(), sPreparedCells) << "a walk adopted a cell after the band stood whole";
            EXPECT_EQ(mRing.getCellsToStand(), 0u);
        }

        /// **A settled walk adopts the nearest cell it wants, whatever the reader handed first.** The
        /// reader runs ahead of the walks under the ask the eye last made, and a move breaks its list
        /// off at a cell the wall decides: adopting in the order the reader handed cells over stood
        /// the same ground in other slots in two runs. So after the eye moves two cells east, every
        /// walk adopts exactly the waiting cell that comes first by the ask's own rule — the nearest
        /// by `CellGrid::distanceSquaredTo`, then the lower cell among equals — and no other.
        TEST_F(RtxCellStreamerTest, settledAWalkAdoptsTheNearestCellItWantsWhateverTheReaderHandedFirst)
        {
            const auto waits = [&](const osg::Vec2i& cell) {
                return mRing.waitsUnder(
                    osg::Vec2f(static_cast<float>(cell.x()) * sCellSize, static_cast<float>(cell.y()) * sCellSize),
                    osg::Vec2f(static_cast<float>((cell.x() + 1)) * sCellSize,
                        static_cast<float>((cell.y() + 1)) * sCellSize));
            };
            const auto waiting = [&] {
                std::vector<osg::Vec2i> found;
                for (std::int32_t x = -8; x <= 14; ++x)
                    for (std::int32_t y = -8; y <= 8; ++y)
                        if (waits(osg::Vec2i(x, y)))
                            found.emplace_back(x, y);
                return found;
            };

            start();
            for (std::int32_t walked = 0; walked < 3; ++walked)
                walk(mWalked++);

            around(osg::Vec3f(2.5f * sCellSize, 0.5f * sCellSize, 0.0f), osg::Vec4i(1, -1, 4, 2));
            walk(mWalked++);

            const Rtx::CellGrid grid;
            const auto first = [&](const std::vector<osg::Vec2i>& cells) {
                return *std::min_element(
                    cells.begin(), cells.end(), [&](const osg::Vec2i& left, const osg::Vec2i& right) {
                        const float leftAway = grid.distanceSquaredTo(left, mAround.mEye);
                        const float rightAway = grid.distanceSquaredTo(right, mAround.mEye);
                        return leftAway != rightAway ? leftAway < rightAway : left < right;
                    });
            };
            for (std::int32_t walked = 0; walked < 20; ++walked)
            {
                const std::vector<osg::Vec2i> before = waiting();
                ASSERT_FALSE(before.empty());
                const osg::Vec2i expected = first(before);

                walk(mWalked++);
                std::vector<osg::Vec2i> after = waiting();
                EXPECT_FALSE(waits(expected)) << "walk " << walked << " left the nearest cell " << expected.x() << ", "
                                              << expected.y() << " waiting";
                after.push_back(expected);
                std::sort(after.begin(), after.end());
                EXPECT_EQ(after, before) << "walk " << walked << " adopted another cell than the nearest";
            }
        }

        /// **A picture of the ground waits for the ground.** A box over a cell the band asked for and
        /// the ring has not adopted waits, and stops waiting on the walk that adopts the cell. A box
        /// that only touches a cell's edge is not over it, and one past the band has nothing to
        /// wait for, as a ring that stood nothing has not.
        TEST_F(RtxCellStreamerTest, aBoxWaitsForTheGroundUnderItUntilItsCellIsHeld)
        {
            const auto square = [](const osg::Vec2i& cell) {
                return std::pair(
                    osg::Vec2f(static_cast<float>(cell.x()) * sCellSize, static_cast<float>(cell.y()) * sCellSize),
                    osg::Vec2f(static_cast<float>((cell.x() + 1)) * sCellSize,
                        static_cast<float>((cell.y() + 1)) * sCellSize));
            };
            const auto waits = [&](const osg::Vec2i& cell) {
                const auto [low, high] = square(cell);
                return mRing.waitsUnder(low, high);
            };

            start();
            const osg::Vec2i eye = Rtx::CellGrid().cellOf(mAround.mEye);
            EXPECT_FALSE(waits(eye)) << "a ring that has walked nothing waits for nothing";

            // Settled, the first walk adopts the nearest cell, which is the eye's own; its square's
            // far edges touch neighbours not yet held.
            walk(mWalked++);
            EXPECT_FALSE(waits(eye)) << "the eye's cell is held, and a touched edge is not under the box";

            const osg::Vec2i far = eye + osg::Vec2i(3, 0);
            EXPECT_TRUE(waits(far)) << "a cell of the band not yet adopted";
            EXPECT_FALSE(waits(eye + osg::Vec2i(20, 0))) << "past the band nothing is coming";

            fill();
            EXPECT_FALSE(waits(far)) << "the walk that adopted it ended the wait";
        }

        /// **The ring's request follows its inputs, the reach among them.** A reach that grows
        /// under an eye standing still asks for the cells it takes in, which a request rebuilt only
        /// where the eye moved would never ask for. And a walk indoors has nothing to stand, where
        /// an exterior band left short before it would keep its shortfall.
        TEST_F(RtxCellStreamerTest, aReachThatGrowsUnderAStillEyeAsksForItsNewCellsAndIndoorsHasNoneToStand)
        {
            start();
            walk(mWalked++);

            // **What a change waits for, by its tier**: the first settled walk holds the eye's cell alone, so the
            // active grid's nine lack eight and the drawn reach's `sPlacedCells`, 69, lack 68.
            EXPECT_EQ(mRing.getCellsToShow(HoldTier::Near), 8u);
            EXPECT_EQ(mRing.getCellsToShow(HoldTier::Shown), sPlacedCells - 1);

            while (mRing.getCellsToStand() > 0 && mWalked < 1000)
                walk(mWalked++);
            ASSERT_EQ(mRing.getHeldCellCount(), sPreparedCells);

            // **The ground stands to the reach and no further**, which is what the trace draws: the
            // eye's own cell, the one whose nearest point is 3.5 cells out, and not the prepared
            // band's corner at 3.5² + 3.5² = 24.5 square cells against 16, nor a cell neither ring
            // holds.
            EXPECT_TRUE(mRing.standsGround(osg::Vec2i(0, 0)));
            EXPECT_TRUE(mRing.standsGround(osg::Vec2i(4, 0)));
            EXPECT_FALSE(mRing.standsGround(osg::Vec2i(4, 4))) << "a held cell past the reach";
            EXPECT_FALSE(mRing.standsGround(osg::Vec2i(6, 0)));

            // **A ground is held `Near` inside the active grid, `Shown` inside the drawn reach, `Hidden` in the band
            // past it and `Kept` past that**: (1, 1) is the grid's corner, which runs from (-1, -1) to (2, 2)
            // exclusive, and (2, 0) the first cell past it; (4, 4) at `sqrt(3.5² + 3.5²) ≈ 4.95` cells is past the
            // reach of four and inside the band of five, and the cells to show are none at either tier.
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(0, 0)), HoldTier::Near);
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(1, 1)), HoldTier::Near);
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(2, 0)), HoldTier::Shown);
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(4, 4)), HoldTier::Hidden);
            EXPECT_EQ(mRing.getCellsToShow(HoldTier::Near), 0u);
            EXPECT_EQ(mRing.getCellsToShow(HoldTier::Shown), 0u);

            // The grid moved a cell east, as a crossing moves it, retiers what it left and what it took.
            mAround.mActiveGrid = osg::Vec4i(0, -1, 3, 2);
            walk(mWalked++);
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(-1, 0)), HoldTier::Shown) << "left behind by the grid";
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(2, 0)), HoldTier::Near) << "taken in by the grid";
            mAround.mActiveGrid = osg::Vec4i(-1, -1, 2, 2);
            walk(mWalked++);

            mAround.mReach += sCellSize;
            walk(mWalked++);
            const std::uint32_t outer = mRing.getCellsToStand();
            EXPECT_GT(outer, 0u) << "the grown band asked for nothing";
            EXPECT_EQ(mRing.getHeldCellCount(), sPreparedCells + 1) << "and its walk adopted nothing new";
            EXPECT_TRUE(mRing.standsGround(osg::Vec2i(4, 4))) << "24.5 against 25 now";
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(4, 4)), HoldTier::Shown) << "inside the grown reach";

            // The grown band's nearest new cells are `sqrt(4.5² + 2.5²) ≈ 5.15` cells out, the first by the cell's
            // order (-5, -3): adopted past the reach of five inside the band of six, then past the band of five and
            // inside the six it keeps.
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(-5, -3)), HoldTier::Hidden);
            mAround.mReach -= sCellSize;
            walk(mWalked++);
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(-5, -3)), HoldTier::Kept);
            mAround.mReach += sCellSize;
            walk(mWalked++);
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(-5, -3)), HoldTier::Hidden);

            mAround.mExterior = false;
            walk(mWalked++);
            EXPECT_EQ(mRing.getCellsToStand(), 0u) << "the exterior's shortfall outlived it";
            EXPECT_FALSE(mRing.standsGround(osg::Vec2i(0, 0))) << "a room stands no ground";
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(0, 0)), HoldTier::Kept) << "indoors the land rests";

            // **A predicted band stands hidden**: outside again with a prediction ten cells east, a cell of its band
            // alone is read, adopted and held `Hidden`; the prediction let go of, the cell goes with what it kept.
            mAround.mExterior = true;
            const PredictedBands::Slot slot = mRing.getPredictedBands().open();
            mRing.getPredictedBands().place(slot, osg::Vec3f(10.5f * sCellSize, 0.5f * sCellSize, 0.0f));
            // Bounded by time and not by walks: what is predicted is not waited for, so the walks race the reader.
            for (const Testing::WaitBound bound(Testing::sHandOverPatience);
                mRing.getGroundTier(osg::Vec2i(13, 0)) == HoldTier::Unheld && !bound.passed();)
            {
                walk(mWalked++);
                std::this_thread::yield();
            }
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(13, 0)), HoldTier::Hidden);
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(0, 0)), HoldTier::Near) << "the active grid's own";
            mRing.getPredictedBands().close(slot);
            walk(mWalked++);
            EXPECT_EQ(mRing.getGroundTier(osg::Vec2i(13, 0)), HoldTier::Unheld) << "past every band's keep";
        }

        /// **A cell is read at the band and let go a cell past it**, so an eye that steps across the
        /// band's edge and back reads nothing again. The band is five cells about the eye, and a cell
        /// is kept to six. One cell east, the band reads the column it gained and keeps the one it
        /// lost; a second cell east lets go of what is past six; and one cell back west, every cell of
        /// the band is still held, because a cell within five of an eye is within six of an eye one
        /// cell from it, and nothing is read. What is left to stand counts the band's cells alone:
        /// nought once the band is whole, however many cells the ring keeps beside it.
        TEST_F(RtxCellStreamerTest, aCellIsReadAtTheBandAndLetGoACellPastIt)
        {
            using Cells = std::set<std::pair<std::int32_t, std::int32_t>>;

            // `withinReach`'s disc, as `cellsWithin` draws it, about an eye at the centre of the cell
            // `eye` columns east of the origin.
            const auto within
                = [](const std::int32_t x, const std::int32_t y, const std::int32_t eye, const float reach) {
                      const auto nearest = [](const std::int32_t away) {
                          return away == 0 ? 0.0f : static_cast<float>(away < 0 ? -away : away) - 0.5f;
                      };
                      const float ax = nearest(x - eye);
                      const float ay = nearest(y);
                      return ax * ax + ay * ay < reach * reach;
                  };
            const auto band = [&](const std::int32_t eye) {
                Cells cells;
                for (std::int32_t x = -12; x <= 12; ++x)
                    for (std::int32_t y = -12; y <= 12; ++y)
                        if (within(x, y, eye, 5.0f))
                            cells.emplace(x, y);
                return cells;
            };
            // What the ring holds once settled at `eye`, having held `held`: the band, and what it
            // held that is still within six.
            const auto settled = [&](const Cells& held, const std::int32_t eye) {
                Cells cells = band(eye);
                for (const auto& [x, y] : held)
                    if (within(x, y, eye, 6.0f))
                        cells.emplace(x, y);
                return cells;
            };
            const auto standAt = [&](const std::int32_t eye) {
                around(osg::Vec3f((static_cast<float>(eye) + 0.5f) * sCellSize, 0.5f * sCellSize, 0.0f),
                    osg::Vec4i(eye - 1, -1, eye + 2, 2));
            };

            start();
            fill();
            Cells held = band(0);
            ASSERT_EQ(held.size(), sPreparedCells);
            ASSERT_EQ(mRing.getHeldCellCount(), sPreparedCells);

            standAt(1);
            const std::uint32_t gained = static_cast<std::uint32_t>(std::ranges::count_if(
                band(1), [&](const std::pair<std::int32_t, std::int32_t>& cell) { return !held.contains(cell); }));
            EXPECT_EQ(fill().mMeshesAdded, gained) << "the column the band gained, one ground each";
            held = settled(held, 1);

            // Kept past the band, by hand: column -5's five, `|dy| <= 2`, 5.5 cells from the new eye
            // and inside six; column -4's four at `|dy|` 3 and 4, `4.5² + 3.5² = 32.5 < 36` and out
            // of the band at 4.5² + 2.5² = 26.5; and column -2's two at `|dy| = 5`, `2.5² + 4.5² =
            // 26.5`, which the old band held at `1.5² + 4.5² = 22.5`.
            EXPECT_EQ(held.size(), std::size_t{ sPreparedCells } + 11u);
            EXPECT_EQ(mRing.getHeldCellCount(), held.size());
            EXPECT_EQ(mRing.getCellsToStand(), 0u) << "a kept cell counted against the band";

            standAt(2);
            fill();
            const Cells before = held;
            held = settled(held, 2);

            // Let go, by hand: column -5's five, 6.5 cells out now, and column -4's four past
            // `|dy| = 2`, `5.5² + 2.5² = 36.5`; column -3 keeps every row to `|dy| = 4`, `4.5² + 3.5²
            // = 32.5`.
            EXPECT_EQ(std::ranges::count_if(before,
                          [&](const std::pair<std::int32_t, std::int32_t>& cell) { return !held.contains(cell); }),
                9);
            EXPECT_EQ(mRing.getHeldCellCount(), held.size());
            EXPECT_EQ(mRing.getCellsToStand(), 0u);

            standAt(1);
            EXPECT_EQ(fill().mMeshesAdded, 0u) << "a cell the eye came back to was read again";
            EXPECT_EQ(mRing.getHeldCellCount(), settled(held, 1).size());
            EXPECT_EQ(mRing.getCellsToStand(), 0u);
        }

        /// **The bands follow the eye once it moved an eighth of a cell over the ground, and not before**: from an eye
        /// near its cell's east side, a sixteenth of a cell east and five hundred units up brings cells of the next
        /// column within the band's radius, and the ring reads none of them, the table not retargeted; an eighth of a
        /// cell from where it was asked, it reads every one, each still most of a cell from the reach.
        TEST_F(RtxCellStreamerTest, theBandsFollowTheEyeOnceItMovedAnEighthOfACell)
        {
            static_assert(CellStreamer::sFollowShare == 0.125f);
            const CellGrid grid(sCellSize);
            const float band = mAround.mReach + sCellSize;
            const auto bandAt = [&](const osg::Vec3f& eye) {
                std::set<std::pair<std::int32_t, std::int32_t>> cells;
                grid.forEachCellWithin(eye, band, [&](const osg::Vec2i& cell) { cells.emplace(cell.x(), cell.y()); });
                return cells;
            };
            const osg::Vec3f asked(0.96f * sCellSize, 0.5f * sCellSize, 0.0f);
            const osg::Vec3f sixteenth = asked + osg::Vec3f(sCellSize / 16.0f, 0.0f, 500.0f);
            const osg::Vec3f eighth = asked + osg::Vec3f(sCellSize / 8.0f, 0.0f, 0.0f);
            std::size_t gained = 0;
            for (const std::pair<std::int32_t, std::int32_t>& cell : bandAt(eighth))
                gained += bandAt(asked).contains(cell) ? 0u : 1u;
            ASSERT_GT(gained, 0u) << "the move brings no cell within the band";
            ASSERT_NE(bandAt(sixteenth), bandAt(asked)) << "the smaller move brings none either";

            mAround.mEye = asked;
            start();
            fill();
            ASSERT_EQ(mRing.getHeldCellCount(), bandAt(asked).size());

            around(sixteenth, mAround.mActiveGrid);
            EXPECT_EQ(fill().mMeshesAdded, 0u) << "retargeted by a sixteenth of a cell and a climb";
            EXPECT_EQ(mRing.getHeldCellCount(), bandAt(asked).size());
            EXPECT_EQ(mRing.getCellsToStand(), 0u);

            around(eighth, mAround.mActiveGrid);
            EXPECT_EQ(fill().mMeshesAdded, gained) << "a ground each cell the band gained";
            EXPECT_EQ(mRing.getHeldCellCount(), bandAt(asked).size() + gained) << "none let go, each within the kept";
            EXPECT_EQ(mRing.getCellsToStand(), 0u);

            // **And a predicted centre likewise**, which the game moves with the player on every frame of a walk.
            // Twenty cells east of the eye, cell (26, 0) is 5.04 cells from the centre and past its band; a sixteenth
            // of a cell's move of the centre brings it within, and it is not read; an eighth's, and it is. What is
            // predicted is not waited for, so each stand is bounded by time, and the reading that must not come is
            // given fifty walks to.
            const osg::Vec3f east(20.0f * sCellSize, 0.0f, 0.0f);
            const osg::Vec2i inBand(24, 0);
            const osg::Vec2i gainedEast(26, 0);
            ASSERT_FALSE(bandAt(asked + east).contains({ gainedEast.x(), gainedEast.y() }));
            ASSERT_TRUE(bandAt(sixteenth + east).contains({ gainedEast.x(), gainedEast.y() }));
            const auto walkUntilHeld = [&](const osg::Vec2i& cell) {
                for (const Testing::WaitBound bound(Testing::sHandOverPatience);
                    mRing.getGroundTier(cell) == HoldTier::Unheld && !bound.passed();)
                {
                    walk(mWalked++);
                    std::this_thread::yield();
                }
                return mRing.getGroundTier(cell);
            };
            const PredictedBands::Slot slot = mRing.getPredictedBands().open();
            mRing.getPredictedBands().place(slot, asked + east);
            EXPECT_EQ(walkUntilHeld(inBand), HoldTier::Hidden);
            mRing.getPredictedBands().place(slot, sixteenth + east);
            for (std::size_t walks = 0; walks < 50; ++walks)
            {
                walk(mWalked++);
                std::this_thread::yield();
            }
            EXPECT_EQ(mRing.getGroundTier(gainedEast), HoldTier::Unheld)
                << "retargeted by a prediction's sixteenth of a cell";
            mRing.getPredictedBands().place(slot, eighth + east);
            EXPECT_EQ(walkUntilHeld(gainedEast), HoldTier::Hidden);
            mRing.getPredictedBands().close(slot);
        }

        /// **A moving eye's walk and a warm crossing reach the heap no more than a still one.** An eye that moves
        /// under its share of a cell keeps the target it asked, so its walk is the steady walk; one that crosses
        /// ten cells east and comes back, twice, lets go of cells and adopts them again into the rows, the slots
        /// and the lists the first crossing grew. What arrived is forgotten after each walk, as the hand-over that
        /// reads it forgets it each frame: a band's masks left to gather pass what the weights keep of their room
        /// (`ArrivedRuns::sKeptBytes`), which the room is then cut back to.
        TEST_F(RtxCellStreamerTest, aMovingEyesWalkAndAWarmCrossingReachTheHeapNoMore)
        {
            const osg::Vec3f home = mAround.mEye;
            const osg::Vec4i grid = mAround.mActiveGrid;
            start();
            fill();
            walk(mWalked++);

            std::size_t moving = 0;
            for (std::uint32_t step = 1; step <= 4; ++step)
            {
                mAround.mEye = home + osg::Vec3f(static_cast<float>(step) * sCellSize / 64.0f, 0.0f, 0.0f);
                moving += Testing::allocationsIn([&] { walk(mWalked++); });
            }
            EXPECT_EQ(moving, 0u);

            const auto stand = [&] {
                for (std::size_t walks = 0; walks < 4 * sPreparedCells + 16; ++walks)
                {
                    const ExtractionStats walked = walk(mWalked++);
                    mScene.clearArrivals();
                    if (walked.mMeshesAdded == 0)
                        return;
                }
                ADD_FAILURE() << "the ring still adopted cells";
            };
            const auto cross = [&] {
                around(home + osg::Vec3f(10.0f * sCellSize, 0.0f, 0.0f), grid + osg::Vec4i(10, 0, 10, 0));
                stand();
                around(home, grid);
                stand();
            };
            cross();
            const std::size_t held = mRing.getHeldCellCount();
            cross();
            ASSERT_EQ(mRing.getHeldCellCount(), held);
            const std::size_t warm = Testing::allocationsIn(cross);
            EXPECT_EQ(warm, 0u);
            EXPECT_EQ(mRing.getHeldCellCount(), held);
        }

        /// **Groundcover stands within its reach, the active grid's cells included, and goes whole past it.** At a
        /// reach of two cells from the eye at (0.5, 0.5) cells, (0, 0) and (2, 0) stand theirs, whose nearest
        /// points are nought and 1.5 cells out, and (6, 0) does not; the game stands no grass for this renderer,
        /// so the active grid's cell is the ring's too. The grass band is the reach and a cell past it.
        ///
        /// **A plant wears upstream's cut and not the model's own**: the fern read as grass is a material apart
        /// from the fern read as a static, cut at half its alpha and marked groundcover, which the static is not.
        TEST_F(RtxCellStreamerTest, groundcoverStandsWithinItsReachAndGoesWholePastIt)
        {
            mStorage.mPlaced = { Placed{ .mCell = osg::Vec2i(3, 0),
                .mModel = "fern.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 400.0f) } };
            FewPlants plants;
            plants.mGrown = {
                { .mCell = osg::Vec2i(0, 0),
                    .mPosition = osg::Vec3f(0.25f * sCellSize, 0.25f * sCellSize, 100.0f),
                    .mIndex = 1 },
                { .mCell = osg::Vec2i(0, 0),
                    .mPosition = osg::Vec3f(0.75f * sCellSize, 0.75f * sCellSize, 200.0f),
                    .mIndex = 2 },
                { .mCell = osg::Vec2i(2, 0),
                    .mPosition = osg::Vec3f(2.5f * sCellSize, 0.5f * sCellSize, 300.0f),
                    .mIndex = 3 },
                { .mCell = osg::Vec2i(6, 0),
                    .mPosition = osg::Vec3f(6.5f * sCellSize, 0.5f * sCellSize, 500.0f),
                    .mIndex = 4 },
            };
            mGroundcover = &plants;
            mAround.mGroundcoverReach = 2.0f * sCellSize;
            start();

            const ExtractionStats stood = fill();
            EXPECT_EQ(stood.mGroundcover, 3u) << "the two plants at home and the one two cells out";
            EXPECT_EQ(stood.mDistantStatics, 1u);
            EXPECT_EQ(stood.mInstances, 4u + sPlacedCells);
            EXPECT_EQ(mRing.getHeldGrassCount(), cellsWithin(3.0f));
            EXPECT_EQ(mRing.getCellsToStand(), 0u) << "what a stop waits out counts the grass too";
            EXPECT_EQ(lifted(), (std::vector<float>{ 105.0f, 205.0f, 305.0f, 405.0f }))
                << "each sheet five units over where its file placed it";

            const auto materialAt = [&](const float height) {
                MaterialIndex worn = sNoRow;
                mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                    if (worn == sNoRow && static_cast<float>(row.mInstance.mTransform.getTrans().z()) == height)
                        worn = row.mInstance.mMaterial;
                });
                return worn;
            };
            const MaterialIndex grass = materialAt(105.0f);
            const MaterialIndex fern = materialAt(405.0f);
            ASSERT_NE(grass, sNoRow);
            ASSERT_NE(fern, sNoRow);
            EXPECT_NE(grass, fern) << "the grass wore the static's material";
            EXPECT_EQ(materialAt(205.0f), grass) << "one material for every plant of one model";
            const Material& cut = mScene.materials().getRows()[grass];
            EXPECT_EQ(cut.mAlphaMode, AlphaMode::Cutout);
            EXPECT_EQ(cut.mAlphaTest,
                (AlphaTest{ .mReference = 128.0f / 255.0f,
                    .mPasses = Shaders::ALPHA_PASSES_AT | Shaders::ALPHA_PASSES_ABOVE }));
            EXPECT_TRUE(cut.mLampLit);
            EXPECT_TRUE(cut.mGroundcover) << "lit as upstream's groundcover";
            EXPECT_FALSE(mScene.materials().getRows()[fern].mGroundcover) << "the static lit as before";

            // Ten cells east, past every plant: the grass goes with its cells, and the band there
            // holds cells of none.
            around(osg::Vec3f(10.5f * sCellSize, 0.5f * sCellSize, 0.0f), osg::Vec4i(9, -1, 12, 2));
            const ExtractionStats away = fill();
            EXPECT_EQ(away.mGroundcover, 0u);
            EXPECT_EQ(mRing.getHeldGrassCount(), cellsWithin(3.0f));
            EXPECT_EQ(lifted(), std::vector<float>{});

            // Home again, read again; and a reach of nought stands none and holds none.
            around(osg::Vec3f(0.5f * sCellSize, 0.5f * sCellSize, 0.0f), osg::Vec4i(-1, -1, 2, 2));
            EXPECT_EQ(fill().mGroundcover, 3u);

            mAround.mGroundcoverReach = 0.0f;
            EXPECT_EQ(walk(mWalked++).mGroundcover, 0u);
            EXPECT_EQ(mRing.getHeldGrassCount(), 0u);
            EXPECT_EQ(lifted(), std::vector<float>{ 405.0f });
        }

        /// **Groundcover under `[Groundcover] point lighting` off wears a material no lamp lights**,
        /// and the same model read as a static is lit as before.
        TEST_F(RtxCellStreamerTest, groundcoverWithoutPointLightingIsAMaterialNoLampLights)
        {
            mStorage.mPlaced = { Placed{ .mCell = osg::Vec2i(3, 0),
                .mModel = "fern.nif",
                .mRefNum = ESM::RefNum{ 1, 0 },
                .mPosition = osg::Vec3f(3.5f * sCellSize, 0.5f * sCellSize, 400.0f) } };
            FewPlants plants;
            plants.mLampLit = false;
            plants.mGrown = { { .mCell = osg::Vec2i(0, 0),
                .mPosition = osg::Vec3f(0.5f * sCellSize, 0.5f * sCellSize, 100.0f),
                .mIndex = 1 } };
            mGroundcover = &plants;
            mAround.mGroundcoverReach = 2.0f * sCellSize;
            start();
            ASSERT_EQ(fill().mGroundcover, 1u);

            std::optional<bool> grass;
            std::optional<bool> fern;
            mScene.placements().forEachPlaced([&](PlacementIndex, const PlacementRow& row) {
                const bool lit = mScene.materials().getRows()[row.mInstance.mMaterial].mLampLit;
                const auto height = static_cast<float>(row.mInstance.mTransform.getTrans().z());
                if (height == 105.0f)
                    grass = lit;
                else if (height == 405.0f)
                    fern = lit;
            });
            EXPECT_EQ(grass, std::optional(false));
            EXPECT_EQ(fern, std::optional(true));
        }

        /// **A reader that throws ends the process where it threw**, and says what it threw.
        /// Nothing catches it on the reader's thread, so the crash catcher's report keeps that
        /// thread's stack; a catch that carried it to the frame handed over the message alone. The
        /// first walk asks and waits, and the wait is where the process ends.
        TEST_F(RtxCellStreamerTest, aReaderThatThrowsEndsTheProcessNamingWhatItThrew)
        {
            mStorage.mThrows = true;
            expectDies(
                [&] {
                    start();
                    walk(mWalked++);
                },
                "a storage that cannot be read");
        }

        /// **A walk that was not told where the world is dies where it happens**, rather than
        /// standing last frame's rings under this frame's eye.
        TEST_F(RtxCellStreamerTest, aWalkThatWasNotToldWhereTheWorldIsDies)
        {
            start();
            walk(mWalked++);
            expectAssertDies([&] { mExtractor.extractWorld(*mEmpty, 0, WalkTold{ .mFrame = mWalked }, mRing); },
                "a call out of its turn");
        }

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

        /// Content whose first image is held until the test lets it go, which holds the reading
        /// thread inside the first cell of its list.
        class HeldContent final : public ContentSource
        {
        public:
            osg::ref_ptr<const osg::Node> getTemplate(VFS::Path::NormalizedView) override { return nullptr; }

            Result<osg::ref_ptr<const osg::Image>, std::string> getImage(const VFS::Path::NormalizedView path) override
            {
                if (!mHeldOnce)
                {
                    mHeldOnce = true;
                    mEntered.release();
                    EXPECT_TRUE(mLetGo.try_acquire_for(Testing::sHandOverPatience)) << "the read was never let go";
                }
                return mImages.get(path);
            }

            ImagesByPath mImages;
            std::binary_semaphore mEntered{ 0 };
            std::binary_semaphore mLetGo{ 0 };

            /// The reading thread's alone.
            bool mHeldOnce = false;
        };

        /// **A room between two walks at one eye forgets the ask the band was counted by**, with the
        /// counts it zeroed. The reader is held inside the band's first cell, so nothing is taken
        /// between the three walks and the third asks exactly what the first did: kept, the ask
        /// answered "unchanged", and the band stood back outside with nought left to stand while
        /// every cell of it was still being read.
        TEST_F(RtxCellStreamerTest, aRoomBetweenTwoWalksAtOneEyeForgetsTheAskTheBandWasCountedBy)
        {
            HeldContent held;
            mRing.setSettled(false);
            mAround.mWorld = CellWorld{
                .mStorage = &mStorage,
                .mGround = &mLand,
                .mContent = &held,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId,
                .mMask = ~0u,
                .mAbove = mEmpty->getStateSet(),
            };

            walk(mWalked++);
            ASSERT_TRUE(held.mEntered.try_acquire_for(Testing::sHandOverPatience)) << "the reader never read";
            const std::uint32_t lacking = mRing.getCellsToStand();
            ASSERT_GT(lacking, 0u) << "the band was whole before anything was read";
            // The whole band entered on that walk and the walk's one adoption is all the rule allows it: with the
            // reader held, the band lacks one cell more than its backlog.
            EXPECT_EQ(mRing.getAdoptionBacklog(), lacking - 1);

            mAround.mExterior = false;
            walk(mWalked++);
            EXPECT_EQ(mRing.getCellsToStand(), 0u) << "a room stands nothing";
            EXPECT_EQ(mRing.getAdoptionBacklog(), 0u) << "a room kept the land's backlog";

            mAround.mExterior = true;
            walk(mWalked++);
            EXPECT_EQ(mRing.getCellsToStand(), lacking) << "back outside, the band counted nothing left";
            EXPECT_EQ(mRing.getAdoptionBacklog(), lacking - 1);

            // The thread is let go and joined while the content it reads still stands.
            held.mLetGo.release();
            mRing.follow(WorldAround{});
        }

        /// A land whose next cell asked of it is held until the test lets it go, which holds the reading thread
        /// inside a cell of a band already standing.
        class ArmedLand final : public Testing::FakeLand
        {
        public:
            bool hasData(const ESM::ExteriorCellLocation cell) override
            {
                if (mArmed.exchange(false))
                {
                    mEntered.release();
                    EXPECT_TRUE(mLetGo.try_acquire_for(Testing::sHandOverPatience)) << "the read was never let go";
                }
                return FakeLand::hasData(cell);
            }

            std::atomic<bool> mArmed{ false };
            std::binary_semaphore mEntered{ 0 };
            std::binary_semaphore mLetGo{ 0 };
        };

        /// **A world changed with cells held and a read in flight stands the new world alone.** The band stands,
        /// the eye goes ten cells east and the reader is held inside the first cell it reads there; then the world
        /// is another's object storage, at the first eye. Everything held is let go of with the reader that lent
        /// it, the read in flight ends into a reader nobody asks, and the new world's band stands on exactly the
        /// rows the first stood on: the same cells, placements, meshes, materials and textures, and none of the
        /// east's. The detach after it finds nothing standing, as after every test.
        TEST_F(RtxCellStreamerTest, aWorldChangedWithCellsHeldAndAReadInFlightStandsTheNewOneAlone)
        {
            ArmedLand land;
            land.mWithData = mLand.mWithData;
            mAround.mWorld = CellWorld{
                .mStorage = &mStorage,
                .mGround = &land,
                .mContent = &mContent,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId,
                .mMask = ~0u,
                .mAbove = mEmpty->getStateSet(),
            };
            const osg::Vec3f home = mAround.mEye;
            const osg::Vec4i grid = mAround.mActiveGrid;
            mRing.follow(mAround);
            fill();
            ASSERT_EQ(mRing.getHeldCellCount(), sPreparedCells);
            const std::uint32_t stood = placed();
            const std::size_t meshes = mScene.meshes().getLiveCount();
            const std::size_t materials = mScene.materials().getLiveCount();
            const std::size_t textures = mScene.textures().getLiveCount();
            ASSERT_EQ(stood, sPlacedCells);

            // Unsettled, so the walk that asks for the east does not wait for the cell the reader is held in.
            land.mArmed = true;
            mRing.setSettled(false);
            around(home + osg::Vec3f(10.0f * sCellSize, 0.0f, 0.0f), grid + osg::Vec4i(10, 0, 10, 0));
            walk(mWalked++);
            ASSERT_TRUE(land.mEntered.try_acquire_for(Testing::sHandOverPatience)) << "the reader never read";
            mRing.setSettled(true);

            // Let go as the world changes: the reader that goes is joined, and it ends its read first.
            FewStatics another;
            mAround.mWorld.mStorage = &another;
            mAround.mEye = home;
            mAround.mActiveGrid = grid;
            land.mLetGo.release();
            mRing.follow(mAround);
            EXPECT_EQ(mRing.getHeldCellCount(), 0u) << "a cell of the world that went is still held";
            EXPECT_EQ(placed(), 0u);

            fill();
            EXPECT_EQ(mRing.getHeldCellCount(), sPreparedCells);
            EXPECT_EQ(mRing.getCellsToStand(), 0u);
            EXPECT_EQ(placed(), stood);
            EXPECT_EQ(mScene.meshes().getLiveCount(), meshes);
            EXPECT_EQ(mScene.materials().getLiveCount(), materials);
            EXPECT_EQ(mScene.textures().getLiveCount(), textures);
            EXPECT_FALSE(groundOf(osg::Vec2i(10, 0)).has_value()) << "a cell of the east read for the world that went";

            // Joined while the land it reads still stands.
            mRing.follow(WorldAround{});
        }

        /// **What the frame gives back is handed at once, into room the reader made when it lent it.** A cell given
        /// back while the reader waits with nothing to read lands in the list its read was filed beside. Two more
        /// are read and adopted and the reader is then held inside a third: each is handed by its own publish, the
        /// second while the reader has not taken the first, into the list that changed places with that one. No
        /// publish reaches the heap: a list grown where it is handed grew by how far the reader lagged. Nothing is
        /// lost on the way: the two reads after are made in the two cells given back, and in no new one.
        TEST(RtxCellSupplyTest, whatIsGivenBackIsHandedAtOnceIntoRoomTheReaderMade)
        {
            ArmedLand land;
            FewStatics storage;
            FewContent content;
            CellSupply supply;
            supply.follow(CellWorld{
                .mStorage = &storage,
                .mGround = &land,
                .mContent = &content,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId,
                .mMask = ~0u,
            });

            // A band of the eye's cell alone, the eye `column` cells east.
            CellsDropped dropped;
            std::vector<PreparedCell*> read;
            std::vector<PreparedGrass*> grass;
            const auto ask = [&](const std::int32_t column) {
                supply.retarget(
                    CellTarget{ .mGrid = CellGrid(sCellSize),
                        .mEye = osg::Vec3f((static_cast<float>(column) + 0.5f) * sCellSize, 0.5f * sCellSize, 0.0f),
                        .mBand = 0.25f * sCellSize,
                        .mKept = 1.25f * sCellSize,
                        .mGrassBand = 0.0f,
                        .mGrassKept = 0.0f,
                        .mPredicted = {},
                        .mActiveGrid = {} },
                    dropped);
            };
            const auto adopt = [&]() -> PreparedCell* {
                if (!supply.awaitFiledFor(
                        std::chrono::duration_cast<std::chrono::milliseconds>(Testing::sHandOverPatience)))
                    return nullptr;
                read.clear();
                supply.collectFiled(read, grass);
                return supply.adoptCell();
            };

            ask(-10);
            PreparedCell* const early = adopt();
            ASSERT_NE(early, nullptr);
            supply.giveBack().mCells.push_back(early);
            EXPECT_EQ(Testing::allocationsIn([&] { supply.publish(); }), 0u);

            ask(0);
            PreparedCell* const first = adopt();
            ask(10);
            PreparedCell* const second = adopt();
            ASSERT_NE(first, nullptr);
            ASSERT_NE(second, nullptr);
            ASSERT_NE(first, second);

            land.mArmed = true;
            ask(20);
            ASSERT_TRUE(land.mEntered.try_acquire_for(Testing::sHandOverPatience)) << "the reader never read";

            for (PreparedCell* const lent : { first, second })
            {
                supply.giveBack().mCells.push_back(lent);
                EXPECT_EQ(Testing::allocationsIn([&] { supply.publish(); }), 0u);
                EXPECT_TRUE(supply.giveBack().empty()) << "a cell given back waited for the reader";
            }

            land.mLetGo.release();
            PreparedCell* const third = adopt();
            ASSERT_NE(third, nullptr);
            EXPECT_NE(third, first) << "read into a cell the reader had not been given back";
            EXPECT_NE(third, second);

            ask(30);
            PreparedCell* const fourth = adopt();
            ask(40);
            PreparedCell* const fifth = adopt();
            ASSERT_NE(fourth, nullptr);
            ASSERT_NE(fifth, nullptr);
            EXPECT_EQ((std::set<PreparedCell*>{ fourth, fifth }), (std::set<PreparedCell*>{ first, second }))
                << "a cell given back was lost on its way";

            for (PreparedCell* const lent : { third, fourth, fifth })
                supply.giveBack().mCells.push_back(lent);
            supply.publish();
        }

        /// **A world made again names what moved**: nothing for one world, and each field that moved in its order,
        /// the worldspace and the mask here.
        TEST(RtxCellWorldTest, aChangeNamesWhatMoved)
        {
            CellWorld from;
            EXPECT_EQ(describeChange(from, from), "");
            CellWorld to = from;
            to.mWorldspace = ESM::RefId::stringRefId("sys::default");
            to.mMask = 1u;
            EXPECT_EQ(describeChange(from, to), "the worldspace, the mask");
        }

        /// **A read no band keeps as it ends is given back and never handed, and the reader reads on.** The thread is
        /// held inside the eye's cell while the eye leaves for a cell ten away, past what the band keeps; let go, it
        /// files the new band's cell and nothing of the old one.
        TEST(RtxCellSupplyTest, aReadNoBandKeepsAsItEndsIsGivenBackAndTheReaderReadsOn)
        {
            FakeLand land;
            FewStatics storage;
            HeldContent content;
            CellSupply supply;
            supply.follow(CellWorld{
                .mStorage = &storage,
                .mGround = &land,
                .mContent = &content,
                .mWorldspace = ESM::Cell::sDefaultWorldspaceId,
                .mMask = ~0u,
            });

            // A band of the eye's cell alone.
            const auto at = [&](const osg::Vec2i& cell) {
                return CellTarget{ .mGrid = CellGrid(sCellSize),
                    .mEye = osg::Vec3f((static_cast<float>(cell.x()) + 0.5f) * sCellSize,
                        (static_cast<float>(cell.y()) + 0.5f) * sCellSize, 0.0f),
                    .mBand = 0.25f * sCellSize,
                    .mKept = 1.25f * sCellSize,
                    .mGrassBand = 0.0f,
                    .mGrassKept = 0.0f,
                    .mPredicted = {},
                    .mActiveGrid = {} };
            };
            CellsDropped dropped;
            EXPECT_FALSE(supply.awaitFiledFor(std::chrono::milliseconds(0))) << "nothing asked, nothing on its way";
            supply.retarget(at(osg::Vec2i(0, 0)), dropped);
            ASSERT_TRUE(content.mEntered.try_acquire_for(Testing::sHandOverPatience)) << "the reader never read";
            EXPECT_FALSE(supply.awaitFiledFor(std::chrono::milliseconds(1))) << "a read in hand, and none filed yet";
            supply.retarget(at(osg::Vec2i(10, 0)), dropped);
            EXPECT_TRUE(dropped.mCells.empty());
            content.mLetGo.release();

            // **A frame that waits is woken by the read it waits for**, well inside its patience.
            EXPECT_TRUE(supply.awaitFiledFor(
                std::chrono::duration_cast<std::chrono::milliseconds>(Testing::sHandOverPatience)));
            supply.awaitOwed(ReadKind::Cell);
            std::vector<PreparedCell*> read;
            std::vector<PreparedGrass*> grass;
            supply.collectFiled(read, grass);
            ASSERT_EQ(read.size(), 1u) << "the cell in hand was handed";
            EXPECT_EQ(read[0]->mCell, osg::Vec2i(10, 0));
            EXPECT_TRUE(grass.empty());
            EXPECT_EQ(supply.adoptCell(), read[0]);
            supply.giveBack().mCells.push_back(read[0]);
            supply.publish();
        }

        /// **A model's room is counted where it stands: lent to a cell, then spare, never both.**
        /// `reuse` keeps the buffers, so the room the tree grew to leaves the lent figure and
        /// reappears whole in the spare one when its one holder gives it back.
        /// **A filled model keeps the room it fills at least half of, and shrinks the rest to what it holds; a spare
        /// keeps what the model left.** Hand-counted on the chains: a hundred reserved and a hundred held is kept;
        /// fifty in the same hundred is exactly half and kept; forty is less than half and shrinks to forty, which is
        /// what stops a model lent from holding the room of the largest model its spare ever held.
        TEST(RtxPreparedModelTest, aFilledModelKeepsItsRoomOnlyWhereItFillsHalfOfIt)
        {
            for (const auto& [held, kept] : { std::pair{ 100u, 100u }, std::pair{ 50u, 100u }, std::pair{ 40u, 40u } })
            {
                PreparedModel model;
                model.mChains.reserve(100);
                model.mChains.resize(held);
                ASSERT_EQ(model.mChains.capacity(), 100u) << "the room this starts from";
                model.trimSlack();
                EXPECT_EQ(model.mChains.size(), held) << "what it holds, kept";
                EXPECT_EQ(model.mChains.capacity(), kept) << held << " of a hundred";

                model.reuse();
                EXPECT_TRUE(model.mChains.empty());
                EXPECT_EQ(model.mChains.capacity(), kept) << "the spare keeps the room the trim left";
            }
        }

        /// **A held cell reused for the next cell is that cell's from its first field**: every
        /// scalar back at its default, every list empty with the room it grew, so a field added to
        /// `HeldCell` is reset with no line of its own.
        TEST(RtxHeldCellTest, aReusedCellKeepsItsRoomAndNothingOfTheLastCell)
        {
            HeldCell held;
            held.mCell = osg::Vec2i(3, -2);
            held.mShown = 5;
            held.mLights.reserve(8);

            held.reuse();
            EXPECT_EQ(held.mCell, osg::Vec2i());
            EXPECT_EQ(held.mShown, 0u);
            EXPECT_TRUE(held.mLights.empty());
            EXPECT_EQ(held.mLights.capacity(), 8u) << "the room the list grew was given back";
        }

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
