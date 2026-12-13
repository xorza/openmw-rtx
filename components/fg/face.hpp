#pragma once

#include <vector>

#include <osg/Node>
#include <osg/ref_ptr>

#include <components/vfs/pathutil.hpp>

namespace Resource
{
    class ResourceSystem;
}

namespace Fg
{
    struct PartBlueprint
    {
        VFS::Path::Normalized mMesh;
    };

    struct FaceBlueprint
    {
        std::vector<float> mSymShape;
        std::vector<float> mAsymShape;
        std::vector<PartBlueprint> mParts;
    };

    struct Face
    {
        struct Part
        {
            osg::ref_ptr<osg::Node> mNode;
            bool mSkinned;
        };

        std::vector<Part> mParts;
    };

    Face buildFace(const FaceBlueprint& blueprint, Resource::ResourceSystem& resources);
}
