#ifndef OPENMW_COMPONENTS_RTX_SHADERS_HOSTTYPES_H
#define OPENMW_COMPONENTS_RTX_SHADERS_HOSTTYPES_H

#include "portable.h"

// What a shared structure is spelled in, said once, so the block does not drift per header.
//
// **A push block carries no padding member, and says where its last member ends.** A block with a
// 64-bit address is rounded to a multiple of eight on this side and not in the shader's block, and
// the range a pipeline declares is the host's size (`pushRangeOf`), which Vulkan lets cover bytes
// the shader does not read. So such a block asserts `offsetof(last) + sizeof(last)` against the
// shader's size, and leaves the rounding to the compiler; a padding member would only grow the
// shader's block to match, and grow an all-`uint` block for nothing.
//
// **The namespace is reopened rather than nested.** Each header still writes
// `namespace Rtx::Shaders` around its own contents, which is where a reader looks for what a name
// belongs to. This only puts the aliases in that namespace first.

#ifdef RTX_HOST

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace Rtx::Shaders {
using ivec2 = glm::ivec2;
using uvec2 = glm::uvec2;
using uvec3 = glm::uvec3;
using vec2 = glm::vec2;
using vec3 = glm::vec3;
using vec4 = glm::vec4;
using uint = std::uint32_t;
using uint64 = std::uint64_t;

// **Packed as the scalar layout reads them**, nothing between the components and each at any multiple of four: glm's
// aligned types, which a define of its own puts under these names, would move every member behind one.
static_assert(sizeof(vec3) == 3 * sizeof(float) && alignof(vec3) == alignof(float));
static_assert(sizeof(vec4) == 4 * sizeof(float) && alignof(vec4) == alignof(float));

// **The builtins a shared scalar curve spells**, so that a curve a test has to call reads on
// this side as it does in the shader: GLSL's `abs`, `atan(y_over_x)`, `clamp(x, lo, hi)`,
// `exp2`, `floor`, `log2`, `max`, `min`, `pow`, `sin` and `sqrt` are the standard library's
// under the same names and the same argument order.
using std::abs;
using std::atan;
using std::clamp;
using std::exp2;
using std::floor;
using std::log2;
using std::max;
using std::min;
using std::pow;
using std::sin;
using std::sqrt;

// Those of a vector, which glm rounds as the device's pinning does (`spirvpin.hpp`): `mix` is `x (1 - a) + y a`.
using glm::mix;
using glm::normalize;
} // namespace Rtx::Shaders

#else

// **Asked for here rather than by each shader that needs it**, so a translation unit cannot get
// it wrong by which header happened to include which.
//
// **A shader that spells no 64-bit type gains nothing by it.** `composite.comp` and
// `wavecolumns.comp` reach this header and neither declares `OpCapability Int64`: the extension
// permits the type and the compiler emits the capability only where one is used.
//
// **The scalar layout and the reference type travel with it, for the same reason.** Every shared
// structure is read in scalar layout and every 64-bit address in one becomes a reference, so a
// shader that includes any of these headers wants all three.
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_buffer_reference2 : require

#define uint64 uint64_t

#endif

#endif
