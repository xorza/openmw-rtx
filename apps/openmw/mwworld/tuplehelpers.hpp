#pragma once

#include <tuple>

namespace MWWorld {
template <typename TupleType, typename Callable>
void tupleForEach(TupleType& tuple, Callable&& f) {
    std::apply([&f](auto&... x) { (f(x), ...); }, tuple);
}
} // namespace MWWorld
