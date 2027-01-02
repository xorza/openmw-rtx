#pragma once

#include <span>

namespace Disk {
class FileSystem;
}

namespace RtxBuild {
/// What a verb is handed: its own arguments, past the verb.
using Arguments = std::span<char* const>;

/// `guard <module.spv>`: the module rewritten in place by `RtxVulkan::guardFloatArithmetic`, the step between `glslc`
/// and the optimizer.
void guard(Disk::FileSystem& disk, Arguments arguments);

/// `pin <module.spv>`: the module rewritten in place by `RtxVulkan::pinModule`, the step every shader takes
/// before `spirv-val`. In place, as `guard` is, because each is a step over the one file of its stage.
void pin(Disk::FileSystem& disk, Arguments arguments);

/// `embed <source.cpp> <module.spv>...`: the C++ source that compiles the modules into the program, as
/// `RtxVulkan::shippedVulkanShaders`.
void embed(Disk::FileSystem& disk, Arguments arguments);

/// `digest`: `RtxVulkan::digestProgram` of the disassembly on standard input, as 32 hex digits — what `omw kernels`
/// names each specialized kernel by, after `spirv-dis --raw-id --no-header`.
void digest(Disk::FileSystem& disk, Arguments arguments);

/// `blue-noise <table.cpp>`: the source that compiles `Rtx::sBlueNoise` in, as `Rtx::makeBlueNoise` makes it.
void blueNoise(Disk::FileSystem& disk, Arguments arguments);

/// `fog-noise <table.cpp>`: the source that compiles `Rtx::sFogNoise` in, as `Rtx::makeFogNoise` makes it.
void fogNoise(Disk::FileSystem& disk, Arguments arguments);

/// `specular-albedo <table.cpp>`: the source that compiles `Rtx::sSpecularAlbedo` in, as
/// `Rtx::makeSpecularAlbedo` makes it.
void specularAlbedo(Disk::FileSystem& disk, Arguments arguments);
} // namespace RtxBuild
