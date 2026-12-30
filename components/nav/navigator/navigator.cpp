#include "navigator.hpp"

#include <components/debug/debuglog.hpp>
#include <components/files/conversion.hpp>
#include <components/nav/store/navmeshtilestore.hpp>
#include <components/nav/tile/recastglobalallocator.hpp>

#include "navigatorimpl.hpp"
#include "navigatorstub.hpp"

namespace Nav {
std::unique_ptr<Navigator> makeNavigator(
    const Settings& settings,
    const std::filesystem::path& cachePath,
    Resource::CacheBudget& budget
) {
    Nav::RecastGlobalAllocator::init();

    std::unique_ptr<NavMeshTileStore> store;
    if (settings.mEnableNavMeshDiskCache) {
        const std::filesystem::path folder = cachePath / sNavMeshTileStoreFolder;
        Log(Debug::Info) << "Using " << Files::pathToUnicodeString(folder) << " to store navigation mesh tiles";
        store = std::make_unique<NavMeshTileStore>(folder);
    }

    return std::make_unique<NavigatorImpl>(settings, std::move(store), budget);
}

std::unique_ptr<Navigator> makeNavigatorStub() {
    return std::make_unique<NavigatorStub>();
}
} // namespace Nav
