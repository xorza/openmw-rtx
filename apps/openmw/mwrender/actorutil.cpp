#include "actorutil.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

#include <components/settings/values.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender {
const std::string& getActorSkeleton(bool firstPerson, bool isFemale, bool isBeast, bool isWerewolf) {
    if (!firstPerson) {
        if (isWerewolf) {
            return Settings::models().mWolfskin.get().value();
        }
        if (isBeast) {
            return Settings::models().mBaseanimkna.get().value();
        }
        if (isFemale) {
            return Settings::models().mBaseanimfemale.get().value();
        }
        return Settings::models().mBaseanim.get().value();
    }
    if (isWerewolf) {
        return Settings::models().mWolfskin1st.get().value();
    }
    if (isBeast) {
        return Settings::models().mBaseanimkna1st.get().value();
    }
    if (isFemale) {
        return Settings::models().mBaseanimfemale1st.get().value();
    }
    return Settings::models().mXbaseanim1st.get().value();
}

bool isDefaultActorSkeleton(VFS::Path::NormalizedView model) {
    return Settings::models().mBaseanimkna.get() == model || Settings::models().mBaseanimfemale.get() == model
        || Settings::models().mBaseanim.get() == model;
}

VFS::Path::Normalized getSheathedModel(const VFS::Path::NormalizedView model) {
    const std::string_view name = model.value();
    const std::size_t dot = std::min(name.rfind('.'), name.size());
    std::string sheathed(name);
    sheathed.insert(dot, "_sh");
    return VFS::Path::Normalized(std::move(sheathed));
}
} // namespace MWRender
