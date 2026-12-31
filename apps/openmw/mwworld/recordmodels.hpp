#pragma once

#include <concepts>
#include <string>
#include <vector>

#include <components/misc/resourcehelpers.hpp>
#include <components/vfs/pathutil.hpp>

#include "esmstore.hpp"

namespace VFS {
class Manager;
}

namespace MWWorld {
/// A record that names a model, which may be none.
template <class Record>
concept ModelRecord = requires(const Record& record) {
    { record.mModel.empty() } -> std::same_as<bool>;
};

/// Adds to `into` the model at `model`, and its `x` sibling where one stands: another file, which the game loads for an
/// actor or an animated object.
inline void appendModel(
    const VFS::Path::NormalizedView model,
    const VFS::Manager& vfs,
    std::vector<std::string>& into
) {
    into.emplace_back(model.value());
    const VFS::Path::Normalized animated = Misc::ResourceHelpers::correctActorModelPath(model, &vfs);
    if (animated != model) {
        into.emplace_back(animated.value());
    }
}

/// `appendModel` of each model that the store's records of this type name.
template <ModelRecord Record>
void appendRecordModels(const ESMStore& store, const VFS::Manager& vfs, std::vector<std::string>& into) {
    for (const Record& record : store.get<Record>()) {
        if (!record.mModel.empty()) {
            appendModel(Misc::ResourceHelpers::correctMeshPath(record.mModel.getNormalized()), vfs, into);
        }
    }
}
} // namespace MWWorld
