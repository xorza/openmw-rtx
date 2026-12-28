#include "cloudmesh.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <osg/Array>
#include <osg/Geometry>
#include <osg/NodeVisitor>
#include <osg/Vec2f>
#include <osg/Vec3f>

#include <components/misc/result.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/shaders/look.h>
#include <components/sky/vertexrules.hpp>
#include <components/vfs/manager.hpp>

#include "sheetfit.hpp"
#include "skymesh.hpp"

namespace Rtx
{
    namespace
    {
        /// Every vertex of the mesh, placed where the graph puts it (`placedVertices`), beside the
        /// sheet coordinate it carries. The vanilla cap's offset is a twentieth of the height
        /// everything else is a ratio against.
        class ShellReader : public osg::NodeVisitor
        {
        public:
            ShellReader()
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
            {
            }

            void apply(osg::Geometry& geometry) override
            {
                const auto* coords = dynamic_cast<const osg::Vec2Array*>(geometry.getTexCoordArray(0));
                const std::size_t first = mPlaced.size();
                if (coords == nullptr || !placedVertices(geometry, getNodePath(), mPlaced))
                    return;
                if (mPlaced.size() - first != coords->size())
                {
                    mPlaced.resize(first);
                    return;
                }

                mCoords.reserve(mCoords.size() + coords->size());
                mAlphas.reserve(mAlphas.size() + coords->size());

                for (std::size_t i = 0; i < coords->size(); ++i)
                {
                    mCoords.push_back((*coords)[i]);

                    // The engine's rows, applied here rather than read: it writes by vertex index
                    // and nothing in the file records what it wrote.
                    const Sky::CloudRow row = Sky::cloudRowOf(i);
                    mAlphas.push_back(row == Sky::CloudRow::Bottom ? 0.0f
                            : row == Sky::CloudRow::Second         ? Shaders::CLOUD_RING_ALPHA
                                                                   : 1.0f);
                }
            }

            std::vector<osg::Vec3f> mPlaced;
            std::vector<osg::Vec2f> mCoords;

            /// What `ModVertexAlphaVisitor::Clouds` would paint each of them with.
            std::vector<float> mAlphas;
        };

        /// The sagitta a mesh's vertices describe, in the units they were modelled in.
        struct Sagitta
        {
            double mHeight = 0.0;
            double mCurvature = 0.0;
        };

        /// The one every vertex agrees on, or nothing where they described no layer at all. Least
        /// squares over `z = h - k r²`, because a cap closed by hand has no vertex at the middle;
        /// over Morrowind's own cap the fit lands within 2.4% of each of its four rings.
        std::optional<Sagitta> fitSurface(const std::vector<osg::Vec3f>& placed)
        {
            double count = 0.0;
            double squared = 0.0;
            double quartic = 0.0;
            double raised = 0.0;
            double weighted = 0.0;

            for (const osg::Vec3f& vertex : placed)
            {
                const double x = vertex.x();
                const double y = vertex.y();
                const double z = vertex.z();
                const double radius = x * x + y * y;

                count += 1.0;
                squared += radius;
                quartic += radius * radius;
                raised += z;
                weighted += radius * z;
            }

            // A mesh whose vertices all stand at one radius says nothing about how a layer falls
            // away. Cauchy-Schwarz puts this ratio in `[0, 1]`, and a thousandth of a radius,
            // squared, is where rounding stops being distinguishable from a ring.
            const double spread = count * quartic - squared * squared;
            if (!(spread > 1.0e-6 * count * quartic))
                return std::nullopt;

            const Sagitta fitted{
                .mHeight = (raised * quartic - squared * weighted) / spread,

                // A layer that rises as it recedes is not one. Nought is the flat plane, which the
                // deck handles as the case it is rather than as one to reject.
                .mCurvature = std::max((squared * raised - count * weighted) / spread, 0.0),
            };

            if (!(fitted.mHeight > 0.0))
                return std::nullopt;

            return fitted;
        }

        /// How much sheet a unit of ground is worth, signed by which way up the sheet is laid, or
        /// nothing where the coordinates described no map: the determinant of the two-by-two the
        /// vertices describe, because a turned tiling is the same tiling.
        std::optional<double> sheetRate(const std::vector<osg::Vec3f>& placed, const std::vector<osg::Vec2f>& coords)
        {
            std::vector<osg::Vec2f> ground;
            ground.reserve(placed.size());
            for (const osg::Vec3f& vertex : placed)
                ground.emplace_back(vertex.x(), vertex.y());

            const std::optional<SheetFit> fit = fitSheet(ground, coords);
            if (!fit.has_value())
                return std::nullopt;

            const double area = fit->mAlongU.x() * fit->mAlongV.y() - fit->mAlongU.y() * fit->mAlongV.x();
            const double rate = std::sqrt(std::abs(area));
            if (!(rate > 0.0))
                return std::nullopt;

            return area < 0.0 ? -rate : rate;
        }

        /// The three radii the engine's fade turns on, in the units the vertices were modelled in,
        /// reduced from the alpha it paints rather than from the ring count.
        osg::Vec3f fadeRadii(const std::vector<osg::Vec3f>& placed, const std::vector<float>& alphas)
        {
            osg::Vec3f reach;
            for (std::size_t i = 0; i < placed.size(); ++i)
            {
                const float radius = std::hypot(placed[i].x(), placed[i].y());
                const std::size_t band = alphas[i] >= 1.0f ? 0u : alphas[i] > 0.0f ? 1u : 2u;

                reach[static_cast<std::int32_t>(band)] = std::max(reach[static_cast<std::int32_t>(band)], radius);
            }

            // A band nobody painted reaches no further than the one inside it, which collapses its
            // stretch of the ramp to nothing rather than running it backwards.
            reach[1] = std::max(reach[1], reach[0]);
            reach[2] = std::max(reach[2], reach[1]);

            return reach;
        }
    }

    CloudShell readCloudShell(const osg::Node& mesh)
    {
        // OSG's visitor API is non-const throughout, and this walk writes nothing.
        ShellReader read;
        const_cast<osg::Node&>(mesh).accept(read);

        // Three vertices is the least a surface can be fitted to.
        if (read.mPlaced.size() < 3)
            return CloudShell{};

        const std::optional<Sagitta> surface = fitSurface(read.mPlaced);
        if (!surface.has_value())
            return CloudShell{};

        const std::optional<double> rate = sheetRate(read.mPlaced, read.mCoords);
        if (!rate.has_value())
            return CloudShell{};

        return CloudShell{
            .mTiles = osg::Vec2f(
                static_cast<float>(surface->mHeight * std::abs(*rate)), static_cast<float>(surface->mHeight * *rate)),
            .mCurvature = static_cast<float>(surface->mCurvature * surface->mHeight),
            .mRings = fadeRadii(read.mPlaced, read.mAlphas) * static_cast<float>(std::abs(*rate)),
        };
    }

    Result<CloudShell, std::string> readCloudShell(Resource::SceneManager& scenes, VFS::Path::NormalizedView mesh)
    {
        // A gap in the content is refused rather than read as a mesh that hangs no layer, as
        // `readNightSky` refuses its.
        if (!scenes.getVFS()->exists(mesh))
            return Err{ "the archives hold no such file" };

        return readCloudShell(*scenes.getTemplate(mesh, false));
    }
}
