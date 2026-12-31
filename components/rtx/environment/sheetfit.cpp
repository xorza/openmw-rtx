#include "sheetfit.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>

#include <glm/geometric.hpp>

namespace Rtx {
glm::dvec2 SheetFit::at(const glm::dvec2& point) const {
    const glm::dvec2 from = point - mMiddle;
    return mMiddleUv + glm::dvec2(glm::dot(mAlongU, from), glm::dot(mAlongV, from));
}

std::optional<SheetFit> fitSheet(const std::span<const glm::vec2> points, const std::span<const glm::vec2> coords) {
    assert(points.size() == coords.size() && "a point with no coordinate of its own");
    if (points.empty()) {
        return std::nullopt;
    }

    SheetFit fit;
    for (std::size_t i = 0; i < points.size(); ++i) {
        fit.mMiddle += glm::dvec2(points[i]);
        fit.mMiddleUv += glm::dvec2(coords[i]);
    }
    const auto taken = static_cast<double>(points.size());
    fit.mMiddle /= taken;
    fit.mMiddleUv /= taken;

    double xx = 0.0;
    double xy = 0.0;
    double yy = 0.0;
    glm::dvec2 alongU;
    glm::dvec2 alongV;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const glm::dvec2 from = glm::dvec2(points[i]) - fit.mMiddle;
        const glm::dvec2 uv = glm::dvec2(coords[i]) - fit.mMiddleUv;
        xx += from.x * from.x;
        xy += from.x * from.y;
        yy += from.y * from.y;
        alongU += from * uv.x;
        alongV += from * uv.y;
    }

    // Cauchy-Schwarz puts this over `xx * yy` in `[0, 1]`, and nought is a line. A thousandth of a
    // radius, squared, is where rounding stops being distinguishable from one.
    const double spread = xx * yy - xy * xy;
    if (!(spread > 1.0e-6 * xx * yy)) {
        return std::nullopt;
    }

    const auto solve = [&](const glm::dvec2& along) {
        return glm::dvec2(yy * along.x - xy * along.y, xx * along.y - xy * along.x) / spread;
    };
    fit.mAlongU = solve(alongU);
    fit.mAlongV = solve(alongV);

    for (std::size_t i = 0; i < points.size(); ++i) {
        fit.mWorst = std::max(fit.mWorst, glm::length(fit.at(glm::dvec2(points[i])) - glm::dvec2(coords[i])));
    }

    return fit;
}
} // namespace Rtx
