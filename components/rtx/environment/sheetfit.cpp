#include "sheetfit.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>

namespace Rtx
{
    osg::Vec2d SheetFit::at(const osg::Vec2d& point) const
    {
        const osg::Vec2d from = point - mMiddle;
        return mMiddleUv + osg::Vec2d(mAlongU * from, mAlongV * from);
    }

    std::optional<SheetFit> fitSheet(const std::span<const osg::Vec2f> points, const std::span<const osg::Vec2f> coords)
    {
        assert(points.size() == coords.size() && "a point with no coordinate of its own");
        if (points.empty())
            return std::nullopt;

        SheetFit fit;
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            fit.mMiddle += osg::Vec2d(points[i]);
            fit.mMiddleUv += osg::Vec2d(coords[i]);
        }
        const auto taken = static_cast<double>(points.size());
        fit.mMiddle /= taken;
        fit.mMiddleUv /= taken;

        double xx = 0.0;
        double xy = 0.0;
        double yy = 0.0;
        osg::Vec2d alongU;
        osg::Vec2d alongV;
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            const osg::Vec2d from = osg::Vec2d(points[i]) - fit.mMiddle;
            const osg::Vec2d uv = osg::Vec2d(coords[i]) - fit.mMiddleUv;
            xx += from.x() * from.x();
            xy += from.x() * from.y();
            yy += from.y() * from.y();
            alongU += from * uv.x();
            alongV += from * uv.y();
        }

        // Cauchy-Schwarz puts this over `xx * yy` in `[0, 1]`, and nought is a line. A thousandth of a
        // radius, squared, is where rounding stops being distinguishable from one.
        const double spread = xx * yy - xy * xy;
        if (!(spread > 1.0e-6 * xx * yy))
            return std::nullopt;

        const auto solve = [&](const osg::Vec2d& along) {
            return osg::Vec2d(yy * along.x() - xy * along.y(), xx * along.y() - xy * along.x()) / spread;
        };
        fit.mAlongU = solve(alongU);
        fit.mAlongV = solve(alongV);

        for (std::size_t i = 0; i < points.size(); ++i)
            fit.mWorst = std::max(fit.mWorst, (fit.at(osg::Vec2d(points[i])) - osg::Vec2d(coords[i])).length());

        return fit;
    }
}
