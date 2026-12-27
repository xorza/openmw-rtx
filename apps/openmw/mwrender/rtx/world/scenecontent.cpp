#include "scenecontent.hpp"

#include <span>
#include <string>

#include <osg/Image>
#include <osg/Node>
#include <osg/ref_ptr>

#include <components/misc/result.hpp>
#include <components/resource/scenemanager.hpp>
#include <components/rtx/image/imagedescription.hpp>
#include <components/vfs/pathutil.hpp>

namespace MWRender
{
    osg::ref_ptr<const osg::Node> SceneContent::getTemplate(const VFS::Path::NormalizedView path)
    {
        // Uncompiled, because nothing here has a context to compile for: `compile` queues
        // the model's OpenGL objects, and this renderer initialises no OpenGL.
        return mScenes.getTemplate(path, false);
    }

    Result<osg::ref_ptr<const osg::Image>, std::string> SceneContent::getImage(const VFS::Path::NormalizedView path)
    {
        return Rtx::openImage(*mScenes.getImageManager(), path);
    }

    void SceneContent::letGo(const std::span<const std::string> paths)
    {
        mScenes.letGo(paths);
    }
}
