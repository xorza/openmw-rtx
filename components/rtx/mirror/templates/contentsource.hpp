#pragma once

#include <span>
#include <string>

#include <osg/Image>
#include <osg/Node>
#include <osg/ref_ptr>

#include <components/misc/result.hpp>
#include <components/vfs/pathutil.hpp>

namespace Rtx
{
    /// Where a cell's content is read from, by path: a model's template, and an image. An interface, so that a ring can
    /// be handed a model by a test that has no loader. The game answers out of `Resource::SceneManager`, whose template
    /// is the one node every clone is copied from.
    class ContentSource
    {
    public:
        virtual ~ContentSource() = default;

        /// The template at `path`, or null where nothing stands for it. Safe to call from any
        /// thread, which is what the game's loader promises of its own.
        virtual osg::ref_ptr<const osg::Node> getTemplate(VFS::Path::NormalizedView path) = 0;

        /// The image at `path`, or why none reads there — `Rtx::openImage`'s answer. Safe from any
        /// thread, as the template is.
        virtual Result<osg::ref_ptr<const osg::Image>, std::string> getImage(VFS::Path::NormalizedView path) = 0;

        /// Lets the source's caches go of `paths`, each a model or an image nothing more will ask for, as
        /// normalised paths: what the preparation asks once the last job that read a file ends. Nothing
        /// for a source that keeps no cache. Safe from any thread.
        virtual void letGo(std::span<const std::string> paths) {}
    };
}
