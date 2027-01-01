#include <cstddef>
#include <cstdint>
#include <iostream>
#include <span>

#include <components/disk/filesystem.hpp>

#include "run.hpp"

// `openmw-rtx-build <verb> <arguments>`: what the build runs to make the ray tracer's sources, one program for
// every step, as `llvm-tblgen` is one generator with a backend a table. It runs in the build alone and no install
// carries it.

int main(std::int32_t argc, char* argv[]) {
    Disk::FileSystem disk;
    return RtxBuild::run(disk, std::span<char* const>(argv, static_cast<std::size_t>(argc)), std::cerr);
}
