#pragma once

#include <components/common/containers/rowindex.hpp>

namespace Rtx {
/// The scene's tables, each a tag its rows are typed by (`SceneDesc`).
struct MeshRows;
struct MaterialRows;
struct TextureRows;
struct PlacementRows;
struct DeformerRows;
struct LightCellRows;

using MeshIndex = RowIndex<MeshRows>;
using MaterialIndex = RowIndex<MaterialRows>;
using TextureIndex = RowIndex<TextureRows>;
using PlacementIndex = RowIndex<PlacementRows>;
using DeformerIndex = RowIndex<DeformerRows>;
using LightCellIndex = RowIndex<LightCellRows>;
} // namespace Rtx
