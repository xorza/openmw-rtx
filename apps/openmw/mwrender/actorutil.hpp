#pragma once

#include <string>

#include <components/vfs/pathutil.hpp>

namespace MWRender {
const std::string& getActorSkeleton(bool firstPerson, bool female, bool beast, bool werewolf);
bool isDefaultActorSkeleton(VFS::Path::NormalizedView model);
/// The model beside `model`, an item's, that shows it sheathed: a weapon's scabbard, or a shield on the back. No record
/// names it, and it stands only where the content brings one.
VFS::Path::Normalized getSheathedModel(VFS::Path::NormalizedView model);
} // namespace MWRender
