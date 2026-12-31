#pragma once

#include <cstdint>

#include <QString>

#include <components/files/configurationmanager.hpp>

#include "filepath.hpp"

namespace QtUtil {
inline QString getUserConfigPathQString(const Files::ConfigurationManager& cfgMgr) {
    return pathToQString(cfgMgr.getUserConfigPath() / Files::openmwCfgFile);
}

inline QStringList getActiveConfigPathsQString(const Files::ConfigurationManager& cfgMgr) {
    const auto& activePaths = cfgMgr.getActiveConfigPaths();
    QStringList result;
    result.reserve(static_cast<std::int32_t>(activePaths.size()));
    for (const auto& path : activePaths) {
        result.append(pathToQString(path / Files::openmwCfgFile));
    }
    return result;
}
} // namespace QtUtil
