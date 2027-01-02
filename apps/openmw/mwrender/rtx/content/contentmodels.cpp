#include "contentmodels.hpp"

#include <algorithm>
#include <memory>

#include <apps/openmw/mwrender/actorutil.hpp>
#include <apps/openmw/mwrender/rtx/world/skyreader.hpp>
#include <apps/openmw/mwrender/terrainsettings.hpp>
#include <apps/openmw/mwrender/terrainstorage.hpp>
#include <apps/openmw/mwworld/esmstore.hpp>
#include <apps/openmw/mwworld/landmanager.hpp>
#include <apps/openmw/mwworld/recordmodels.hpp>
#include <components/esm3/loadacti.hpp>
#include <components/esm3/loadalch.hpp>
#include <components/esm3/loadappa.hpp>
#include <components/esm3/loadarmo.hpp>
#include <components/esm3/loadbody.hpp>
#include <components/esm3/loadbook.hpp>
#include <components/esm3/loadclot.hpp>
#include <components/esm3/loadcont.hpp>
#include <components/esm3/loadcrea.hpp>
#include <components/esm3/loaddoor.hpp>
#include <components/esm3/loadingr.hpp>
#include <components/esm3/loadland.hpp>
#include <components/esm3/loadligh.hpp>
#include <components/esm3/loadlock.hpp>
#include <components/esm3/loadltex.hpp>
#include <components/esm3/loadmgef.hpp>
#include <components/esm3/loadmisc.hpp>
#include <components/esm3/loadnpc.hpp>
#include <components/esm3/loadprob.hpp>
#include <components/esm3/loadrepa.hpp>
#include <components/esm3/loadstat.hpp>
#include <components/esm3/loadweap.hpp>
#include <components/resource/resourcehelpers.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/sceneutil/util.hpp>
#include <components/settings/values.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender {
namespace {
/// Beside each of `Record`'s models, its `_sh` sibling where one stands: the scabbard or the
/// holstered shield an actor that sheathes the item wears, which no record names
/// (`ActorAnimation::updateHolsteredWeapon`, `ActorAnimation::updateHolsteredShield`).
template <MWWorld::ModelRecord Record>
void addSheaths(const MWWorld::ESMStore& store, const VFS::Manager& vfs, std::vector<std::string>& into) {
    for (const Record& record : store.get<Record>()) {
        if (record.mModel.empty()) {
            continue;
        }
        const VFS::Path::Normalized sheath = getSheathedModel(Resource::correctMeshPath(record.mModel.getNormalized()));
        if (vfs.exists(sheath)) {
            into.emplace_back(sheath.value());
        }
    }
}
} // namespace

std::vector<std::string> contentModels(const MWWorld::ESMStore& store, Resource::ResourceSystem& resources) {
    const VFS::Manager& vfs = *resources.getVFS();
    std::vector<std::string> models;
    MWWorld::appendRecordModels<ESM::Activator>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Potion>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Apparatus>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Armor>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::BodyPart>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Book>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Clothing>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Container>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Creature>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Door>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Ingredient>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Light>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Lockpick>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Miscellaneous>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::NPC>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Probe>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Repair>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Static>(store, vfs, models);
    MWWorld::appendRecordModels<ESM::Weapon>(store, vfs, models);

    // Under the settings the game sheathes with, read as `ActorAnimation` reads them: a shield's model
    // is its armour's or one of the armour's body parts' (`ActorAnimation::getShieldMesh`).
    if (Settings::game().mWeaponSheathing) {
        addSheaths<ESM::Weapon>(store, vfs, models);
    }
    if (Settings::game().mShieldSheathing) {
        addSheaths<ESM::Armor>(store, vfs, models);
        addSheaths<ESM::BodyPart>(store, vfs, models);
    }

    std::vector<VFS::Path::Normalized> sky;
    std::vector<VFS::Path::Normalized> skyTextures;
    SkyReader::listAssets(vfs, sky, skyTextures);
    for (const VFS::Path::Normalized& model : sky) {
        models.emplace_back(model.value());
    }

    std::ranges::sort(models);
    models.erase(std::ranges::unique(models).begin(), models.end());
    return models;
}

std::vector<Rtx::PreparationLayer> contentLayers(const MWWorld::ESMStore& store, Resource::ResourceSystem& resources) {
    // A storage of its own for its rule alone: the game's is the rendering manager's, which stands
    // after the loading screen, and is made as this one is.
    // The storage is asked for its rule alone, which reads no land.
    MWWorld::LandManager lands(store, resources);
    const std::unique_ptr<TerrainStorage> storage = makeTerrainStorage(resources, lands);

    const VFS::Manager& vfs = *resources.getVFS();
    std::vector<Rtx::PreparationLayer> layers;
    const auto add = [&](VFS::Path::NormalizedView texture) {
        const Terrain::LayerInfo info
            = storage->getLayerInfo(Resource::correctTexturePath(texture, vfs), ESM::GameFormat::TES3);
        layers.push_back(
            Rtx::PreparationLayer{
                .mDiffuse = std::string(info.mDiffuseMap.value()), .mNormal = std::string(info.mNormalMap.value()) }
        );
    };
    add(ESM::Land::sDefaultTexture);
    for (const auto& [id, path] : store.get<ESM::LandTexture>()) {
        add(path.getNormalized());
    }

    std::ranges::sort(layers, [](const Rtx::PreparationLayer& a, const Rtx::PreparationLayer& b) {
        return a.mDiffuse < b.mDiffuse;
    });
    layers.erase(
        std::ranges::unique(
            layers,
            [](const Rtx::PreparationLayer& a, const Rtx::PreparationLayer& b) { return a.mDiffuse == b.mDiffuse; }
        ).begin(),
        layers.end()
    );
    return layers;
}

std::vector<std::string> contentTextures(const MWWorld::ESMStore& store, Resource::ResourceSystem& resources) {
    const VFS::Manager& vfs = *resources.getVFS();
    std::vector<std::string> textures;
    for (const ESM::MagicEffect& effect : store.get<ESM::MagicEffect>()) {
        if (!effect.mParticle.empty()) {
            textures.emplace_back(Resource::correctTexturePath(effect.mParticle.getNormalized(), vfs).value());
        }
    }
    for (const VFS::Path::Normalized& sheet : SceneUtil::getGlowTextureNames()) {
        textures.emplace_back(sheet.value());
    }

    std::ranges::sort(textures);
    textures.erase(std::ranges::unique(textures).begin(), textures.end());
    return textures;
}
} // namespace MWRender
