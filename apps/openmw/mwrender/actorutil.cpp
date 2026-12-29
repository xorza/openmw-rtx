#include "actorutil.hpp"

#include <cstddef>

#include <components/settings/values.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender
{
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

std::string addSuffixBeforeExtension(const std::string& filename, const std::string& suffix) {
    std::size_t dotPos = filename.rfind('.');

    // No extension found; return the original filename with suffix appended
    if (dotPos == std::string::npos) {
        return filename + suffix;
    }

    // Insert the suffix before the dot (extension) and return the new filename
    return filename.substr(0, dotPos) + suffix + filename.substr(dotPos);
}
} // namespace MWRender
