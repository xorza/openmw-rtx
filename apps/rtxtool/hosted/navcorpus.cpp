#include "navcorpus.hpp"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <utility>
#include <variant>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/world.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/navmeshplaceloader.hpp>
#include <apps/openmw/mwworld/navmeshplaces.hpp>
#include <components/contentstore/key.hpp>
#include <components/crashcatcher/crashinstall.hpp>
#include <components/esm3/loadcell.hpp>
#include <components/esm3/readerscache.hpp>
#include <components/misc/parallel.hpp>
#include <components/nav/navigator/bakeplace.hpp>
#include <components/nav/navigator/navigator.hpp>
#include <components/nav/tile/agentvoxels.hpp>
#include <components/nav/tile/buildsettings.hpp>

namespace RtxTool {
namespace {
CellAddress addressOf(const MWWorld::NavMeshPlace& place) {
    if (const auto* const exterior = std::get_if<MWWorld::ExteriorPlace>(&place)) {
        return CellAddress::exterior(exterior->mCell.x(), exterior->mCell.y());
    }
    return CellAddress::interior(std::get<MWWorld::InteriorPlace>(place).mCell->mName);
}
} // namespace

std::vector<Nav::CorpusTile> gatherCorpus(const CellAddress& only, const std::uint32_t every) {
    MWBase::World& world = *MWBase::Environment::get().getWorld();
    const Nav::BuildSettings& settings = world.getNavigator()->getSettings().mRecast;
    std::vector<MWWorld::NavMeshPlace> places = MWWorld::collectNavMeshPlaces(world.getStore());
    if (!only.empty()) {
        std::erase_if(places, [&](const MWWorld::NavMeshPlace& place) { return addressOf(place) != only; });
    }

    // Not the world's, which it reads its own cells by.
    ESM::ReadersCache readers;
    MWWorld::NavMeshPlaceLoader loader(
        world.getStore(), readers, *MWBase::Environment::get().getResourceSystem(), settings
    );

    std::mutex mutex;
    std::map<ContentStore::Key, Nav::CorpusTile> tiles;
    const Crash::HangPause waiting;
    Misc::runInParallel(
        "corpus", places.size(), Misc::Hands::Every, std::stop_token{}, [] { return 0; },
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
