#pragma once

#include <array>

#include <osg/Vec2f>
#include <osg/Vec3f>

#include <components/rtx/common/index.hpp>
#include <components/rtx/shaders/sky.h>

namespace Rtx
{
    /// Morrowind's night sky, read off the mesh the rasterizer draws it with: a star field over the whole
    /// dome and six more sheets over patches of it (three nebulae, the warrior, the mage and the thief).
    /// Read at load rather than transcribed, because a replaced mesh would make a table silently wrong.
    struct NightSky
    {
        /// One painted patch: a sheet laid across a piece of the sky. The fields are
        /// `Shaders::SkyPatch`'s, before the star sphere's turn.
        struct Patch
        {
            TextureIndex mTexture = sNoRow;

            /// Where its middle points, and how far its furthest corner reaches from there in radians.
            osg::Vec3f mDirection{ 0.0f, 0.0f, 1.0f };
            float mAngularRadius = 0.0f;

            /// Which plane the sheet is laid straight in, and how.
            bool mOverhead = false;
            osg::Vec3f mAcross{};
            osg::Vec3f mDown{};
            osg::Vec2f mLow{};
            osg::Vec2f mHigh{};

            /// `Shaders::STAR_RADIANCE` of a constellation, `Shaders::NEBULA_RADIANCE` of a wash.
            float mRadiance = 0.0f;
        };

        /// The field over the whole dome, and the sheet it is painted with.
        TextureIndex mField = sNoRow;

        /// How much sky one tile of that sheet covers, in radians; the unwrap is isotropic, which keeps a
        /// star round. The median over every edge, so a mesh that disagrees with itself somewhere still
        /// lands where most of it says, and a whole number of tiles around the sky.
        float mTile = 0.0f;

        /// The elevation the field fades out below, in radians. `MWRender::ModVertexAlphaVisitor`
        /// draws a vertex of that dome only where its authored colour is white, so the ring the
        /// engine keeps is the lowest one this reaches.
        float mHorizon = 0.0f;

        std::array<Patch, Shaders::SKY_PATCH_COUNT> mPatches;

        /// What every sheet on this mesh adds to the sky's mean radiance, linear, at full fade: each
        /// sheet's mean texel times the share of the hemisphere it covers, so the nebulae light a bounce
        /// that escapes. A mean, because a cosine lobe is a hemisphere and the mean over the whole sky is
        /// the term a diffuse gather wants; read once at load.
        osg::Vec3f mGlow;
    };
}
