#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include <osg/Matrixd>
#include <osg/Matrixf>
#include <osg/Vec2i>
#include <osg/Vec3d>
#include <osg/Vec3f>

#include <components/misc/worldposition.hpp>
#include <components/rtx/shaders/scene.h>

#include "worldtransform.hpp"

namespace Rtx
{
    /// Where a space the scene is laid in begins in the world's: a corner of a grid of tiles, in x and y. The frame's
    /// is the corner nearest the eye, and a row's the corner nearest its own place. What the device is handed is a
    /// place less this, the difference taken in doubles and narrowed once, so an eye is never a tile from nought and
    /// a step beside it is a two-thousandth of a unit on any land (`docs/architecture.md`, "The scene's space
    /// begins at the corner of the cell grid nearest the eye").
    ///
    /// **Heights are the world's**: no content stands a place high enough for a float to step coarsely there, and
    /// a water level, a roof over the rain and the fog's floor stay the numbers the game says.
    class SceneOrigin
    {
    public:
        /// One tile's side, in units: Morrowind's cell. A power of two, so a whole number of tiles is exact in a
        /// float as in a double, and the difference of two origins moves nothing off its bits.
        static constexpr double sTile = double{ Shaders::SCENE_TILE };

        /// The last tile a corner stands at along an axis, either way. The difference of two corners is then a
        /// whole number a float holds, and so are its units. A place past it, where a float of the game's steps
        /// by five hundred units, is laid about the last corner and keeps the rest in its own number.
        static constexpr std::int32_t sTilesMost = 1 << 20;

        /// The world's own origin: what a scene nothing has stood an eye in is described about.
        constexpr SceneOrigin() = default;

        /// The corner nearest `place`: within half a tile of it along both axes, so what is laid about it steps
        /// by a two-thousandth of a unit at the coarsest. **A function of the place and of nothing before it**, so
        /// a frame's picture is its eye's wherever the eye came from, and two runs stand on the same origins.
        ///
        /// A place with no number along an axis, a camera the game handed a number that is none, is laid about
        /// the world's own there.
        static SceneOrigin nearest(const Misc::WorldPosition& place)
        {
            return SceneOrigin(tileNearest(place.x()), tileNearest(place.y()));
        }

        /// Which tile's corner it is, counted from the world's own.
        osg::Vec2i getTile() const { return osg::Vec2i(mTileX, mTileY); }

        /// Where it stands in the world.
        Misc::WorldPosition getWorld() const { return Misc::WorldPosition(mTileX * sTile, mTileY * sTile, 0.0); }

        /// A place in the world, in the scene's space: **the one narrowing of a place that is drawn**, of its
        /// difference from the origin and never of the place.
        osg::Vec3f about(const Misc::WorldPosition& world) const { return osg::Vec3f(world - getWorld()); }

        /// A place in the scene's space, in the world: to a double's step there, under a billionth of a unit
        /// a hundred cells out.
        Misc::WorldPosition inWorld(const osg::Vec3f& about) const { return getWorld() + osg::Vec3d(about); }

        /// A transform to the world, to the scene's space, before it is narrowed: for what composes or inverts it
        /// first, as a row's motion is `inverse(now) * before` of two of these.
        osg::Matrixd aboutWide(const WorldTransform& world) const
        {
            osg::Matrixd wide = world.toMatrix();
            wide.setTrans(world.getTrans() - getWorld());
            return wide;
        }

        /// A transform to the world, to the scene's space: what a row holds.
        osg::Matrixf about(const WorldTransform& world) const { return osg::Matrixf(aboutWide(world)); }

        bool operator==(const SceneOrigin& other) const = default;

    private:
        constexpr SceneOrigin(const std::int32_t tileX, const std::int32_t tileY)
            : mTileX(tileX)
            , mTileY(tileY)
        {
        }

        static std::int32_t tileNearest(const double along)
        {
            if (!std::isfinite(along))
                return 0;
            const double most{ sTilesMost };
            return static_cast<std::int32_t>(std::clamp(std::floor(along / sTile + 0.5), -most, most));
        }

        std::int32_t mTileX = 0;
        std::int32_t mTileY = 0;
    };

    /// What part of one of a field's own tiles `tiles` of them come to past the whole ones under them: where a
    /// field laid over the world and repeating every tile is read at a scene's origin, taken in double so that no
    /// distance is too long to reduce. In [0, 1], and one only where the part is within a float's rounding of the
    /// next tile, which a field that repeats reads as it reads nought.
    inline float partOfTile(const double tiles)
    {
        return static_cast<float>(tiles - std::floor(tiles));
    }
}
