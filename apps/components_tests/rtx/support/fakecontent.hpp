#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <semaphore>
#include <stdexcept>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <osg/Array>
#include <osg/FrontFace>
#include <osg/Geometry>
#include <osg/Group>
#include <osg/Image>
#include <osg/Material>
#include <osg/Matrix>
#include <osg/MatrixTransform>
#include <osg/Node>
#include <osg/Quat>
#include <osg/Switch>
#include <osg/Vec2i>
#include <osg/Vec3f>
#include <osg/Vec4f>
#include <osg/ref_ptr>

#include <components/esm/refid.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/refnum.hpp>
#include <components/misc/constants.hpp>
#include <components/misc/result.hpp>
#include <components/nifosg/autotransform.hpp>
#include <components/rtx/common/index.hpp>
#include <components/rtx/mirror/cells/read/groundcoversource.hpp>
#include <components/rtx/mirror/templates/contentsource.hpp>
#include <components/rtx/scene/light.hpp>
#include <components/sceneutil/lightcommon.hpp>
#include <components/terrain/objectstorage.hpp>
#include <components/terrain/pagedcellref.hpp>
#include <components/vfs/pathutil.hpp>

#include "bound.hpp"
#include "fakeland.hpp"
#include "geometry.hpp"
#include "graph.hpp"
#include "image.hpp"

namespace Rtx::Testing
{
    inline constexpr float sCellSize = static_cast<float>(Constants::CellSizeInUnits);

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
    inline SceneUtil::LightCommon describeLamp(std::int32_t flags)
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

        void collect(float, const osg::Vec2i& startCell, ESM::RefId, Terrain::RefKinds kinds, Terrain::RefCollector&,
            std::vector<Terrain::PagedCellRef>& into) const override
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
            mCollected.fetch_add(1);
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

        /// How many cells the reading thread asked for.
        mutable std::atomic<std::size_t> mCollected{ 0 };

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
        osg::ref_ptr<osg::Image> mBark = makeBark();

        osg::ref_ptr<osg::Group> mTree = makeSheet(300.0f, 5.0f);
        osg::ref_ptr<osg::Group> mFern = makeSheet(20.0f, 5.0f);

        /// A tree's sheet under a clockwise front, as a content file's `NiStencilProperty` states one.
        osg::ref_ptr<osg::Group> mMirrored = makeMirrored();

        /// A sheet 512 units square laid with its texture once, (0,0) to (1,1): each triangle spans twice an area
        /// of 512² = 2^18 units and of 1 in its coordinates, so its UV density is 2^-18 and its footprint, half the
        /// log of that, -9.
        osg::ref_ptr<osg::Group> mPanel = makePanel();

        /// A fern's sheet that glows, which the size rule never thins.
        osg::ref_ptr<osg::Group> mEmber = makeEmber();

        /// The model of the `flame` and the `dark` lamps: a sheet eight units across that glows, and its
        /// `AttachLight` 30 units up under a transform 10 units along x — `sLanternAnchor`.
        osg::ref_ptr<osg::Group> mLantern = makeLantern();

        /// A `NightDaySwitch` of two sheets, the day's lifted five units and the night's seven,
        /// whose file opens on the night's.
        osg::ref_ptr<osg::Group> mWindow = makeWindow();

        /// A lantern's glow card: a sheet lifted 20 units in the frame of a billboard 60 units up, which turns the
        /// lift with it, so where the sheet stands says where the billboard faces.
        osg::ref_ptr<osg::Group> mGlow = makeGlow();

        /// A template whose triangles name a vertex it does not have, and how often it was
        /// asked for.
        osg::ref_ptr<osg::Group> mBroken = makeBroken();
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

    private:
        // Named, and no lambda beside each member: MSVC numbers a header's lambdas by the source that includes it, and
        // the linker, which keeps one definition a number, then hands a member another's.
        static osg::ref_ptr<osg::Image> makeBark()
        {
            osg::ref_ptr<osg::Image> image = makeImage("textures/bark.dds", 4, 4);
            std::fill_n(image->data(), image->getTotalSizeInBytes(), static_cast<std::uint8_t>(128));
            return image;
        }

        osg::ref_ptr<osg::Group> makeMirrored() const
        {
            osg::ref_ptr<osg::Group> root = makeSheet(300.0f, 5.0f);
            root->getOrCreateStateSet()->setAttribute(new osg::FrontFace(osg::FrontFace::CLOCKWISE));
            return root;
        }

        osg::ref_ptr<osg::Group> makePanel() const
        {
            osg::ref_ptr<osg::Group> root = makeSheet(256.0f, 0.0f);
            osg::Geometry& sheet = *root->getChild(0)->asGroup()->getChild(0)->asGeometry();
            osg::ref_ptr<osg::Vec2Array> coords = new osg::Vec2Array;
            for (const osg::Vec2f corner :
                { osg::Vec2f(0.0f, 0.0f), osg::Vec2f(1.0f, 0.0f), osg::Vec2f(1.0f, 1.0f), osg::Vec2f(0.0f, 1.0f) })
                coords->push_back(corner);
            sheet.setTexCoordArray(0, coords, osg::Array::BIND_PER_VERTEX);
            return root;
        }

        osg::ref_ptr<osg::Group> makeEmber() const
        {
            osg::ref_ptr<osg::Material> glow = new osg::Material;
            glow->setEmission(osg::Material::FRONT_AND_BACK, osg::Vec4f(1.0f, 0.5f, 0.0f, 1.0f));

            osg::ref_ptr<osg::Group> root = makeSheet(20.0f, 5.0f);
            root->getOrCreateStateSet()->setAttribute(glow);
            return root;
        }

        osg::ref_ptr<osg::Group> makeLantern() const
        {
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
        }

        osg::ref_ptr<osg::Group> makeWindow() const
        {
            osg::ref_ptr<osg::Switch> branches = new osg::Switch;
            branches->setName(Constants::NightDayLabel);
            branches->addChild(makeSheet(300.0f, 5.0f), false);
            branches->addChild(makeSheet(300.0f, 7.0f), true);

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(branches);
            return root;
        }

        osg::ref_ptr<osg::Group> makeGlow() const
        {
            osg::ref_ptr<NifOsg::AutoTransform> billboard = new NifOsg::AutoTransform;
            billboard->setScale(1.0f);
            billboard->setRotation(osg::Quat());
            billboard->setTranslation(osg::Vec3f(0.0f, 0.0f, 60.0f));
            billboard->addChild(makeSheet(40.0f, 20.0f));

            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(billboard);
            return root;
        }

        static osg::ref_ptr<osg::Group> makeBroken()
        {
            osg::ref_ptr<osg::Group> root = new osg::Group;
            root->addChild(makeIndexPastItsVertices());
            return root;
        }
    };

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
                EXPECT_TRUE(mLetGo.try_acquire_for(sHandOverPatience)) << "the read was never let go";
            }
            return mImages.get(path);
        }

        ImagesByPath mImages;
        std::binary_semaphore mEntered{ 0 };
        std::binary_semaphore mLetGo{ 0 };

        /// The reading thread's alone.
        bool mHeldOnce = false;
    };

    /// A land whose next cell asked of it is held until the test lets it go, which holds the reading thread
    /// inside a cell of a band already standing.
    class ArmedLand final : public FakeLand
    {
    public:
        bool hasData(const ESM::ExteriorCellLocation cell) override
        {
            if (mArmed.exchange(false))
            {
                mEntered.release();
                EXPECT_TRUE(mLetGo.try_acquire_for(sHandOverPatience)) << "the read was never let go";
            }
            return FakeLand::hasData(cell);
        }

        std::atomic<bool> mArmed{ false };
        std::binary_semaphore mEntered{ 0 };
        std::binary_semaphore mLetGo{ 0 };
    };
}
