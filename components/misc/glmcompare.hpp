#pragma once

#include <compare>

#include <glm/fwd.hpp>

// Found by ADL, so glm vectors can key ordered containers the way osg vectors did.
namespace glm
{
template <length_t L, typename T, qualifier Q>
constexpr std::compare_three_way_result_t<T> operator<=>(const vec<L, T, Q>& lhs, const vec<L, T, Q>& rhs) {
    for (length_t i = 0; i < L - 1; ++i) {
        if (const auto order = lhs[i] <=> rhs[i]; std::is_neq(order)) {
            return order;
        }
    }
    return lhs[L - 1] <=> rhs[L - 1];
}
} // namespace glm
