#include "lampglow.hpp"

#include <algorithm>
#include <cstdint>
#include <ranges>

#include <osg/Array>
#include <osg/BoundingBox>
#include <osg/Geometry>
#include <osg/Material>
#include <osg/Matrix>
#include <osg/Node>
#include <osg/NodeVisitor>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Transform>
#include <osg/Vec3f>

#include <components/nifosg/nifloader.hpp>

#include "material.hpp"

namespace SceneUtil
{
    namespace
    {
        osg::Matrix under(const osg::NodePath& path)
        {
            return path.empty() ? osg::Matrix() : osg::computeLocalToWorld(osg::NodePath(path.begin() + 1, path.end()));
        }

        float halfLongest(const osg::BoundingBoxf& box)
        {
            const osg::Vec3f size = box._max - box._min;
            return std::max({ size.x(), size.y(), size.z() }) * 0.5f;
        }

        bool isLit(const auto& colour)
        {
            return colour.r() > 0 || colour.g() > 0 || colour.b() > 0;
        }

        /// Whether any vertex is coloured, in either of the two formats `NifOsg::Loader` keeps colours in.
        bool anyIsLit(const osg::Array* colours)
        {
            const auto lit = [](const auto& colour) { return isLit(colour); };
            if (const auto* floats = dynamic_cast<const osg::Vec4Array*>(colours))
                return std::ranges::any_of(*floats, lit);
            const auto* bytes = dynamic_cast<const osg::Vec4ubArray*>(colours);
            return bytes != nullptr && std::ranges::any_of(*bytes, lit);
        }

        /// Whether `geometry`, at the end of `path`, states an emission: by the material nearest it, or by its
        /// vertices' colours where that material takes them for one, as `getEmissionColor` in the game's shaders does.
        bool emits(const osg::NodePath& path, const osg::Geometry& geometry)
        {
            for (const osg::Node* node : std::views::reverse(path))
            {
                const osg::StateSet* state = node->getStateSet();
                const osg::StateAttribute* stated
                    = state != nullptr ? state->getAttribute(osg::StateAttribute::MATERIAL) : nullptr;
                if (stated == nullptr)
                    continue;

                if (const auto* own = dynamic_cast<const Material*>(stated))
                {
                    const bool painted = own->getVertexColorMode() == VertexColorModes::Emission;
                    return own->getEmissiveMultiplier() > 0.0f
                        && (painted ? anyIsLit(geometry.getColorArray()) : isLit(own->getEmission()));
                }
                const auto* plain = dynamic_cast<const osg::Material*>(stated);
                return plain != nullptr && isLit(plain->getEmission(osg::Material::FRONT));
            }
            return false;
        }

        class GlowVisitor : public osg::NodeVisitor
        {
        public:
            explicit GlowVisitor(const osg::Vec3f& anchor)
                : osg::NodeVisitor(TRAVERSE_ALL_CHILDREN)
                , mAnchor(anchor)
            {
            }

            void apply(osg::Node& node) override
            {
                if (!hidden(node))
                    traverse(node);
            }

            void apply(osg::Geometry& geometry) override
            {
                const auto* vertices = dynamic_cast<const osg::Vec3Array*>(geometry.getVertexArray());
                if (hidden(geometry) || vertices == nullptr)
                    return;

                const osg::Matrix place = under(getNodePath());
                osg::BoundingBoxf box;
                for (const osg::Vec3f& vertex : *vertices)
                    box.expandBy(vertex * place);
                if (!box.valid())
                    return;

                if (emits(getNodePath(), geometry))
                    mGlowing.expandBy(box);

                // A flat sheet holds nothing inside it.
                const osg::Vec3f size = box._max - box._min;
                const bool holds = std::min({ size.x(), size.y(), size.z() }) > 0.0f && box.contains(mAnchor);
                if (holds && (!mHolding.valid() || halfLongest(box) < halfLongest(mHolding)))
                    mHolding = box;
            }

            osg::BoundingBoxf mGlowing;
            osg::BoundingBoxf mHolding;

        private:
            /// Whether the file hides `node`, which the loader marks with a mask of its own.
            static bool hidden(const osg::Node& node)
            {
                const std::uint32_t mask = NifOsg::Loader::getHiddenNodeMask();
                return mask != 0 && node.getNodeMask() == mask;
            }

            osg::Vec3f mAnchor;
        };
    }

    std::optional<float> glowRadiusOf(const osg::Node& model, const osg::Vec3f& anchor)
    {
        // OSG's visitor API is non-const throughout, and the walk writes nothing.
        GlowVisitor visitor(anchor);
        const_cast<osg::Node&>(model).accept(visitor);

        const osg::BoundingBoxf& box = visitor.mGlowing.valid() ? visitor.mGlowing : visitor.mHolding;
        if (!box.valid() || !(halfLongest(box) > 0.0f))
            return std::nullopt;
        return halfLongest(box);
    }

    osg::Vec3f anchorUnder(const osg::Node& model, const osg::Node& light)
    {
        const osg::NodePathList paths = light.getParentalNodePaths(const_cast<osg::Node*>(&model));
        for (const osg::NodePath& path : paths)
            if (!path.empty() && path.front() == &model)
                return osg::Vec3f() * under(path);
        return osg::Vec3f();
    }
}
