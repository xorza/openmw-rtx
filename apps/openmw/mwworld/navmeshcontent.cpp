#include "navmeshcontent.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

#include <components/common/language/result.hpp>
#include <components/common/text/algorithm.hpp>
#include <components/contentstore/vfsstamp.hpp>
#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/files/conversion.hpp>
#include <components/nav/store/tilekey.hpp>
#include <components/nav/store/tilestore.hpp>
#include <components/nav/tile/buildsettings.hpp>
#include <components/platform/filestat.hpp>
#include <components/settings/values.hpp>
#include <components/vfs/pathutil.hpp>

#include "recordmodels.hpp"

namespace MWWorld {
namespace {
/// The models of the records whose class collides (`Class::getCollisionType`) and those of the actors, whose size is
/// read off them, each once.
std::vector<std::string> collectModels(const ESMStore& store, const VFS::Manager& vfs) {
    std::vector<std::string> models;
    appendRecordModels<ESM::Activator>(store, vfs, models);
    appendRecordModels<ESM::Container>(store, vfs, models);
    appendRecordModels<ESM::Door>(store, vfs, models);
    appendRecordModels<ESM::Light>(store, vfs, models);
    appendRecordModels<ESM::Static>(store, vfs, models);
    appendRecordModels<ESM::Creature>(store, vfs, models);
    // A person's record names none of these.
    appendModel(Settings::models().mBaseanim.get(), vfs, models);
    appendModel(Settings::models().mBaseanimkna.get(), vfs, models);

    std::ranges::sort(models);
    models.erase(std::ranges::unique(models).begin(), models.end());
    return models;
}
} // namespace

ContentStore::Key makeNavMeshContentKey(
    const ESMStore& store,
    const std::span<const std::filesystem::path> files,
    const VFS::Manager& vfs,
    const Nav::BuildSettings& settings,
    const Nav::AgentBounds& outdoors
) {
    ContentStore::Digest digest("navmesh content", Nav::TileStore::sVersion);
    Nav::addSettings(digest, settings);
    digest.add(settings.mSwimHeightScale);
    digest.add(outdoors.mShapeType);
    digest.add(std::span<const float>(outdoors.mHalfExtents.ptr(), 3));

    // In the order they are loaded, which is part of what they come to.
    for (const std::filesystem::path& file : files) {
        if (Common::ciEqual(Files::pathToUnicodeString(file.extension()), ".omwscripts")) {
            continue; // names scripts and holds no record
        }
        digest.add(std::span<const char>(Files::pathToUnicodeString(file)));
        const Result<Platform::FileStat, std::error_code> stat = Platform::statOf(file);
        if (stat.isOk()) {
            digest.add(stat.value().mSize);
            digest.add(stat.value().mModified.time_since_epoch().count());
            digest.add(stat.value().mChanged.count());
        }
    }
    for (const std::string& model : collectModels(store, vfs)) {
        digest.add(std::span<const char>(model));
        const std::optional<ContentStore::VfsStamp> stamp = ContentStore::stampOf(vfs, VFS::Path::Normalized(model));
        digest.add(stamp.has_value() ? stamp->mKey : ContentStore::Key{});
    }
    return digest.getKey();
}
} // namespace MWWorld
