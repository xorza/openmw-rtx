#pragma once

#include <components/rtx/image/imageshape.hpp>
#include <components/rtx/image/textureencoding.hpp>

namespace osg
{
    class Image;
}

namespace Rtx
{
    /// Whether `file` read as `encoding` has its chain made: none in a format the scene refuses (`describeImage`) or
    /// at a side no build lays (`ChainBuild::buildsAt`); a
    /// normal or data map's, whose replacers' chains use wrong filters; any file's that carries none and is more than a
    /// texel; and a loose file's, encoded to BC7 (`ChainPass`). A block colour's own chain stands as the file holds it.
    bool isChainMade(const osg::Image& file, TextureEncoding encoding);

    /// **The shape a file's texels stand as**, from its header alone: its own chain, or the chain made of it in the
    /// form `ChainPass` makes for the file's kind. A BC1 file of one level with a cut is made in BC7 where this says
    /// its own format, which only its texels tell: the completion answers the shape it was made in.
    ImageShape shapeOfFile(const osg::Image& file, const osg::Image* partner, TextureEncoding encoding);
}
