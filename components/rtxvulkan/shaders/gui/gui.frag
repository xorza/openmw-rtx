#version 460

#extension GL_GOOGLE_include_directive : require

#include "lib/census.glsl"
#include "shared/gui.h"
#include "shared/sets.h"

layout(set = SET_PASS, binding = GUI_BIND_TEXTURE) uniform sampler2D uTexture;

layout(constant_id = GUI_SPEC_PREMULTIPLIED) const bool PREMULTIPLIED = false;
layout(constant_id = GUI_SPEC_IS_PICTURE) const bool IS_PICTURE = false;
layout(constant_id = GUI_SPEC_IS_HDR) const bool IS_HDR = false;
layout(constant_id = GUI_SPEC_PAPER_WHITE_NITS) const float PAPER_WHITE_NITS = 203.0;

layout(location = 0) in vec4 inColour;
layout(location = 1) in vec2 inTexCoord;

layout(location = 0) out vec4 outColour;

vec3 srgbToLinear(vec3 c)
{
    return pow(max(c, vec3(0.0)), vec3(2.2));
}

// Converts linear scRGB (1.0 = 80 nits, Rec.709 primaries) to HDR10 Rec.2020 PQ (ST.2084) [0, 1]
vec3 scRgbToHdr10Pq(vec3 scRgb)
{
    // Exact ITU-R BT.709 -> BT.2020 linear matrix (column-major in GLSL)
    const mat3 rec709ToRec2020
        = mat3(0.6274040, 0.0690970, 0.0163916, 0.3292820, 0.9195400, 0.0880132, 0.0433136, 0.0113612, 0.8955950);

    vec3 rec2020Nits = max(rec709ToRec2020 * (scRgb * 80.0), vec3(0.0));
    vec3 y = clamp(rec2020Nits / 10000.0, vec3(0.0), vec3(1.0));

    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;

    vec3 ym1 = pow(y, vec3(m1));
    return pow((c1 + c2 * ym1) / (1.0 + c3 * ym1), vec3(m2));
}

void main()
{
    vec4 tint = PREMULTIPLIED ? vec4(inColour.rgb * inColour.a, inColour.a) : inColour;
    vec4 texel = textureLod(uTexture, inTexCoord, 0.0);

    if (!IS_HDR)
    {
        outColour = texel * tint;
        countNotFinite(outColour);
        return;
    }

    if (IS_PICTURE)
    {
        // Full-screen scene output is linear scRGB from tone.comp -> encode to HDR10 Rec.2020 PQ
        vec4 linearPic = texel * tint;
        outColour = vec4(scRgbToHdr10Pq(linearPic.rgb), linearPic.a);
        countNotFinite(outColour);
        return;
    }

    const float uiPaperWhiteScale = PAPER_WHITE_NITS / 80.0;
    vec3 tintLinear = srgbToLinear(inColour.rgb);
    float alpha = texel.a * inColour.a;

    vec3 texLinear;
    if (PREMULTIPLIED)
    {
        // PictureTracer already ran toneMapHdr in linear space and premultiplied by texel.a
        texLinear = texel.rgb * tintLinear * inColour.a;
    }
    else
    {
        // Standard MyGUI textures are sRGB straight-alpha -> scaled to PAPER_WHITE_NITS
        texLinear = srgbToLinear(texel.rgb) * tintLinear * uiPaperWhiteScale;
    }

    outColour = vec4(scRgbToHdr10Pq(texLinear), alpha);
    countNotFinite(outColour);
}
