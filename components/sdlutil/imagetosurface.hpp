#pragma once

#include <memory>

struct SDL_Surface;

namespace osg
{
class Image;
}

namespace SDLUtil
{
using SurfaceUniquePtr = std::unique_ptr<SDL_Surface, void (*)(SDL_Surface*)>;

/// Convert an osg::Image to an SDL_Surface.
SurfaceUniquePtr imageToSurface(osg::Image* image, bool flip = false);

} // namespace SDLUtil
