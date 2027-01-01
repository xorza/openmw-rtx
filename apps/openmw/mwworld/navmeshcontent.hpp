#pragma once

#include <filesystem>
#include <span>

#include <components/contentstore/key.hpp>
#include <components/nav/types/agentbounds.hpp>

namespace Disk {
class FileSystem;
}

namespace Nav {
struct BuildSettings;
}

namespace VFS {
class Manager;
}

namespace MWWorld {
class ESMStore;

/// A digest of all that the navigation mesh of the content is made from but the code: the settings, the size everyone
/// paths at outdoors, the stamps of the content `files`, the records that collide or bring an actor, as the load
/// scripts left them, and the stamps of the models those name.
///
/// **Nothing is read but the stamps**, so a file changed with its stamp kept goes unseen. That costs tiles built in
/// play and never gives a wrong one, as each tile is keyed by its own ground.
ContentStore::Key makeNavMeshContentKey(
    Disk::FileSystem& disk,
    const ESMStore& store,
    std::span<const std::filesystem::path> files,
    const VFS::Manager& vfs,
    const Nav::BuildSettings& settings,
    const Nav::AgentBounds& outdoors
);
} // namespace MWWorld
