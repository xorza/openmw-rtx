#include "navcorpus.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <utility>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwworld/navmeshplaceloader.hpp>
#include <apps/openmw/mwworld/navmeshplaces.hpp>
#include <components/common/locking/mutex.hpp>
#include <components/contentstore/key.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/nav/navigator/bakeplace.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/threads/threadsystem.hpp>

#include "navplaces.hpp"

namespace RtxTool {
std::vector<Nav::CorpusTile> gatherCorpus(
    Threads::ThreadSystem& threads,
    const CellAddress& only,
    const std::uint32_t every
) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    const Nav::BuildSettings& settings = world.getNavigator()->getSettings().mRecast;
    const std::vector<MWWorld::NavMeshPlace> places = choosePlaces(only);

    MWWorld::NavMeshPlaceLoader loader(
        world.getStore(), world.getLandManager(), *MWBase::Environment::get().getResourceSystem(), settings
    );

    Mutex mutex{ "nav corpus" };
    std::map<ContentStore::Key, Nav::CorpusTile> tiles;
    const Crash::HangPause waiting;
    threads.runInParallel(
        "corpus", places.size(), Threads::Hands::Every, Threads::Priority::Normal, std::stop_token{}, [] { return 0; },
        [&](const std::size_t at) {
            const std::unique_ptr<const MWWorld::LoadedPlace> place = loader.load(places[at], std::stop_token{});
            std::optional<std::vector<Nav::Ground>> grounds
                = Nav::gatherPlace(place->mScene, place->mTiles, settings, std::stop_token{});
            const std::scoped_lock lock(mutex);
            for (Nav::Ground& ground : *grounds) {
                if (!Nav::isInCorpus(ground.mKey, every)) {
                    continue;
                }
                Nav::CorpusTile& tile = tiles[ground.mKey];
                tile.mGeometry = std::move(ground.mGeometry);
                tile.mSizes.insert(tile.mSizes.end(), place->mSizes.begin(), place->mSizes.end());
            }
        }
    );

    std::vector<Nav::CorpusTile> corpus;
    corpus.reserve(tiles.size());
    for (auto& [key, tile] : tiles) {
        std::ranges::sort(tile.mSizes);
        const auto repeated = std::ranges::unique(tile.mSizes);
        tile.mSizes.erase(repeated.begin(), repeated.end());
        corpus.push_back(std::move(tile));
    }
    return corpus;
}
} // namespace RtxTool
