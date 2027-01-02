/*
  This file is a modified version of cc9cii's work, and includes changes made by others
  under OpenMW's license. The original copyright notice is preserved below.

  Copyright (C) 2019, 2020 cc9cii

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.

  cc9cii cc9c@iinet.net.au
*/
#include "fgfilemanager.hpp"

#include <cstdint>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

#include <osg/Vec3f>

#include <components/debug/debuglog.hpp>
#include <components/vfs/manager.hpp>

#include "cachestats.hpp"
#include "heldbytes.hpp"

namespace Resource {
namespace {
template <class Value>
std::uint64_t arrayBytes(const std::vector<Value>& values) {
    return std::uint64_t{ values.capacity() } * sizeof(Value);
}

std::uint64_t heldBytes(const Fg::Egm& file) {
    std::uint64_t bytes = 0;
    for (const auto* const modes : { &file.mSymMorphModes, &file.mAsymMorphModes }) {
        bytes += arrayBytes(*modes);
        for (const std::vector<osg::Vec3f>& mode : *modes) {
            bytes += arrayBytes(mode);
        }
    }
    return bytes;
}

std::uint64_t heldBytes(const Fg::Egt& file) {
    std::uint64_t bytes = 0;
    for (const auto* const modes : { &file.mSymTextureModes, &file.mAsymTextureModes }) {
        bytes += arrayBytes(*modes);
        for (const Fg::Egt::Mode& mode : *modes) {
            bytes += arrayBytes(mode.mValues);
        }
    }
    return bytes;
}

std::uint64_t heldBytes(const Fg::Ctl& file) {
    std::uint64_t bytes = 0;
    for (const auto* const controls : { &file.mSymShapeLinearControls, &file.mAsymShapeLinearControls,
             &file.mSymTextureLinearControls, &file.mAsymTextureLinearControls }) {
        bytes += arrayBytes(*controls);
        for (const Fg::Ctl::LinearControl& control : *controls) {
            bytes += arrayBytes(control.mCoefficients) + textBytes(control.mLabel);
        }
    }
    for (const Fg::Ctl::RaceGroupControls& group : file.mRaceGroups) {
        for (const Fg::Ctl::OffsetLinearControl* const control :
            { &group.mAgeShape, &group.mAgeTexture, &group.mGenderShape, &group.mGenderTexture }) {
            bytes += arrayBytes(control->mCoefficients);
        }
    }
    return bytes;
}
} // namespace

FgFileManager::FgFileManager(const VFS::Manager* vfs, CacheBudget& budget)
    : GenericBudgetedResourceManager(vfs, budget) {}

template <class T, auto read>
std::shared_ptr<const T> FgFileManager::get(VFS::Path::NormalizedView mesh, VFS::Path::ExtensionView extension) {
    VFS::Path::Normalized path(mesh);
    path.changeExtension(extension);
    const std::shared_ptr<const FgFile> file = mCache->getOrLoad(path.value(), [&] {
        Loaded<std::shared_ptr<const FgFile>> loaded;
        if (mVFS->exists(path)) {
            try {
                T parsed = read(mVFS->get(path));
                loaded.mBytes = sizeof(FgFile) + heldBytes(parsed);
                loaded.mValue = std::make_shared<const FgFile>(std::move(parsed));
            } catch (const std::exception& e) {
                Log(Debug::Error) << "Failed to load " << path << ": " << e.what();
            }
        }
        return loaded;
    });
    if (file == nullptr) {
        return nullptr;
    }
    return std::shared_ptr<const T>(file, &std::get<T>(*file));
}

std::shared_ptr<const Fg::Egm> FgFileManager::getEgm(VFS::Path::NormalizedView mesh) {
    return get<Fg::Egm, Fg::readEgm>(mesh, VFS::Path::ExtensionView("egm"));
}

std::shared_ptr<const Fg::Egt> FgFileManager::getEgt(VFS::Path::NormalizedView mesh) {
    return get<Fg::Egt, Fg::readEgt>(mesh, VFS::Path::ExtensionView("egt"));
}

std::shared_ptr<const Fg::Ctl> FgFileManager::getCtl(VFS::Path::NormalizedView path) {
    return get<Fg::Ctl, Fg::readCtl>(path, VFS::Path::ExtensionView("ctl"));
}

void FgFileManager::reportStats(std::uint32_t frameNumber, osg::Stats* stats) const {
    Resource::reportStats("FaceGen", frameNumber, mCache->getStats(), *stats);
}
} // namespace Resource
