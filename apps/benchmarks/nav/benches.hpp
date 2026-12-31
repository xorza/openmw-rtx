#pragma once

#include <memory>

/// What each source of the binary registers. A bench's time is divided by its counter `per` where it has one, which is
/// how many of what it measures one iteration does, and its label is a digest of what it was given and one of what came
/// of it: `omw micro` reads both.
namespace Nav::Benches {
struct Workload;

/// The stages of a tile, each over all the tiles of `workload`, on one thread and on every one the process may use.
void registerTileBuild(std::shared_ptr<const Workload> workload);

void registerScene();

void registerStore();

void registerQueries();
} // namespace Nav::Benches
