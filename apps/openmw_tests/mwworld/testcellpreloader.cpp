#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <span>
#include <thread>

#include <gtest/gtest.h>

#include <osg/Group>
#include <osg/Vec3f>
#include <osg/Vec4i>
#include <osg/ref_ptr>

#include <apps/components_tests/rtx/support/bound.hpp>
#include <apps/components_tests/rtx/support/fakeland.hpp>
#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwworld/cell.hpp>
#include <apps/openmw/mwworld/cellpreloader.hpp>
#include <apps/openmw/mwworld/cellstore.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/positioncellgrid.hpp>
#include <apps/openmw/mwworld/worldmodel.hpp>
#include <components/esm/formid.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/esm4/loadcell.hpp>
#include <components/misc/constants.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/sceneutil/workqueue.hpp>
#include <components/terrain/view.hpp>
#include <components/terrain/world.hpp>
#include <components/vfs/manager.hpp>

namespace MWWorld
{
    namespace
    {
        /// A terrain that preloads nothing, and hands out the view the preloader resets on its worker.
        class EmptyTerrain final : public Terrain::World
        {
        public:
            /// `land` outlives the terrain, whose base owns none.
            EmptyTerrain(osg::Group* parent, Rtx::Testing::FakeLand& land)
                : World(parent, &land, 0, ESM::Cell::sDefaultWorldspaceId)
            {
            }

            std::unique_ptr<Terrain::View> createView() override { return std::make_unique<View>(); }

        private:
            struct View final : Terrain::View
            {
                void reset() override {}
            };
        };

        /// **A terrain preloaded stays loaded for the caches' expiry delay, and no longer**: preloaded at ten seconds
        /// under a delay of five, it is loaded up to fifteen and not at fifteen, within a cell of where it was asked
        /// and not two cells off. The preloader read the delay off the scene manager, whose cache a budget keeps
        /// and which holds none, so a played session found no terrain loaded at any crossing.
        TEST(MWWorldCellPreloaderTest, aTerrainPreloadedStaysLoadedForTheExpiryDelay)
        {
            const VFS::Manager vfs;
            Resource::ResourceSystem resources(&vfs, 5.0, nullptr);
            const osg::ref_ptr<osg::Group> root = new osg::Group;
            Rtx::Testing::FakeLand land;
            EmptyTerrain terrain(root, land);
            CellPreloader preloader(&resources, nullptr, &terrain, nullptr, nullptr);
            preloader.setWorkQueue(std::make_shared<SceneUtil::WorkQueue>(1));

            const PositionCellGrid asked{ osg::Vec3f(100.0f, 200.0f, 300.0f), osg::Vec4i(-1, -1, 2, 2) };
            EXPECT_FALSE(preloader.isTerrainLoaded(asked, 10.0)) << "before anything was preloaded";
            preloader.setTerrainPreloadPositions(std::span(&asked, 1));

            // The worker's item, noticed done by the cache's update, which stamps what loaded.
            const Rtx::Testing::WaitBound bound(Rtx::Testing::sHandOverPatience);
            while (!preloader.isTerrainLoaded(asked, 10.0))
            {
                ASSERT_FALSE(bound.passed()) << "the terrain's preload never read as loaded";
                std::this_thread::yield();
                preloader.updateCache(10.0);
            }

            EXPECT_TRUE(preloader.isTerrainLoaded(asked, 14.9));
            EXPECT_FALSE(preloader.isTerrainLoaded(asked, 15.0)) << "past the delay";

            const auto cell = static_cast<float>(Constants::CellSizeInUnits);
            PositionCellGrid near = asked;
            near.mPosition.x() += cell - 1.0f;
            EXPECT_TRUE(preloader.isTerrainLoaded(near, 10.0));
            PositionCellGrid far = asked;
            far.mPosition.x() += 2.0f * cell;
            EXPECT_FALSE(preloader.isTerrainLoaded(far, 10.0));

            // **The delay read is the one last set**, as a run that holds every cache for good sets it. On a system
            // no preloader works over: the preloader's worker updates the caches of the one above while this runs.
            Resource::ResourceSystem held(&vfs, 5.0, nullptr);
            EXPECT_EQ(held.getExpiryDelay(), 5.0);
            held.setExpiryDelay(std::numeric_limits<double>::infinity());
            EXPECT_EQ(held.getExpiryDelay(), std::numeric_limits<double>::infinity());
        }

        /// **A cell preloaded already is stamped whatever the budget says, and one not preloaded is the budget's to
        /// refuse**: what a door's destination and its eight neighbours go through each frame the player stands near
        /// it. Nine cells preloaded at nought under a delay of five; with the caches past their budget they are asked
        /// again at four, which stamps all nine and adds no tenth; at eight, past the delay from their first stamp,
        /// none has expired, where a destination stamped alone lost its eight neighbours; and at nine and a half, past
        /// the delay from their last, all have.
        TEST(MWWorldCellPreloaderTest, aPreloadedCellIsStampedWhateverTheBudgetSays)
        {
            ESMStore store;
            std::deque<ESM4::Cell> records;
            for (std::uint32_t at = 0; at < 10; ++at)
            {
                ESM4::Cell& record = records.emplace_back();
                record.mId = ESM::FormId{ .mIndex = 0x100 + at, .mContentFile = 0 };
                record.mCellFlags = ESM4::CELL_Interior;
                store.getWritable<ESM4::Cell>().insertStatic(record);
            }
            ESM::ReadersCache readersCache;
            WorldModel worldModel(store, readersCache);
            MWBase::Environment environment;
            environment.setWorldModel(worldModel);
            environment.setESMStore(store);
            std::deque<CellStore> cells;
            for (const ESM4::Cell& record : records)
                cells.emplace_back(Cell(record), store, readersCache).load();

            const VFS::Manager vfs;
            Resource::ResourceSystem resources(&vfs, 5.0, nullptr);
            const osg::ref_ptr<osg::Group> root = new osg::Group;
            Rtx::Testing::FakeLand land;
            EmptyTerrain terrain(root, land);
            CellPreloader preloader(&resources, nullptr, &terrain, nullptr, nullptr);
            preloader.setWorkQueue(std::make_shared<SceneUtil::WorkQueue>(1));
            preloader.setExpiryDelay(5.0);
            preloader.setMaxCacheSize(20);

            for (std::size_t at = 0; at < 9; ++at)
                preloader.preload(cells[at], 0.0);
            ASSERT_EQ(preloader.getCacheSize(), 9u);

            resources.getCacheBudget().limit(0);
            ASSERT_FALSE(preloader.admitsPreload());
            for (std::size_t at = 0; at < 10; ++at)
                preloader.preload(cells[at], 4.0);
            EXPECT_EQ(preloader.getCacheSize(), 9u) << "the tenth, not preloaded, refused";

            preloader.updateCache(8.0);
            EXPECT_EQ(preloader.getCacheSize(), 9u) << "stamped at four, each of the nine";
            preloader.updateCache(9.5);
            EXPECT_EQ(preloader.getCacheSize(), 0u);
        }
    }
}
