#ifndef OPENMW_COMPONENTS_RTX_SHADERS_BRDF_H
#define OPENMW_COMPONENTS_RTX_SHADERS_BRDF_H

#include "hosttypes.h"
#include "look.h"
#include "portable.h"
#include "scene.h"

// The surface every lit solid is: glTF 2.0's metal and roughness, a GGX lobe with Smith's
// height-correlated masking and Schlick's Fresnel over a Lambert base. A vanilla surface is this
// surface with a reflectance of nought, which `SPECULAR_EDGE_SCALE` makes reflect exactly nothing.
//
// **Shared, because two sides evaluate the lobe and they have to evaluate one lobe.** The shader
// takes it at every light a surface is lit by and draws its bounce from it; `Rtx::SpecularAlbedo`
// integrates it over the hemisphere on the host, once, by the same draw, into the table the shader
// reads the lobe's energy back out of. A table integrated from a second copy of these would
// compensate a lobe the shader does not draw.

#ifdef RTX_HOST
namespace Rtx::Shaders
{
#endif

    /// How many nodes the specular albedo table has along each of its axes: the square root of the
    /// cosine to the eye, and the perceptual roughness. Node `i` stands at `i / (SIZE - 1)` of its
    /// axis, so the first and the last are on the edges, and a lookup blends the four around it —
    /// `specularTableColumn` and `specularTableRow` say where a point falls, and
    /// `specularTableCosine` and `specularTableRoughness` where a node stands.
    ///
    /// **Nodes on the edges, and not cells about centres**, because the lobe's albedo moves fastest
    /// there: from roughness 0.984 to one it falls by a sixteenth. **The cosine by its square root**,
    /// because a smooth lobe's albedo falls from 1 to 0.89 and climbs back within a cosine of 0.03
    /// of grazing, where the root puts eleven nodes and an even axis two.
    ///
    /// **Sixty-four**: against the integrals drawn with 2^15 samples a point, a white metal's
    /// compensation is then within 1e-2 under a cosine of 0.05 and 9e-4 elsewhere, three times
    /// nearer than 32 nodes. 32 KiB.
    const uint SPECULAR_TABLE_SIZE = 64u;

    /// Where a cosine to the eye falls along the table's first axis, in nodes, held to the table.
    RTX_SHADER float specularTableColumn(float cosine)
    {
        const float last = float(SPECULAR_TABLE_SIZE - 1u);
        return clamp(sqrt(max(cosine, 0.0f)) * last, 0.0f, last);
    }

    /// Where a perceptual roughness falls along the table's second axis, in nodes, held to the table.
    RTX_SHADER float specularTableRow(float roughness)
    {
        const float last = float(SPECULAR_TABLE_SIZE - 1u);
        return clamp(roughness * last, 0.0f, last);
    }

    /// The cosine to the eye node `column` stands at: the square of its place along the axis.
    RTX_SHADER float specularTableCosine(uint column)
    {
        const float root = float(column) / float(SPECULAR_TABLE_SIZE - 1u);
        return root * root;
    }

    /// The perceptual roughness node `row` stands at.
    RTX_SHADER float specularTableRoughness(uint row)
    {
        return float(row) / float(SPECULAR_TABLE_SIZE - 1u);
    }

    /// Where a point falls among the table's nodes: the node under it on each axis, the node past
    /// it held to the table's edge, and how far between the two it stands.
    struct SpecularTableTaps
    {
        uint mLeft;
        uint mRight;
        uint mTop;
        uint mBottom;
        float mAcross;
        float mDown;
    };

    /// The four nodes about a cosine to the eye and a perceptual roughness. With
    /// `specularTableBlend`, the one lookup the host's table and the shader both read the lobe's
    /// integrals through: a second copy of it would be a second place the two could part.
    RTX_SHADER SpecularTableTaps specularTableTaps(float cosine, float roughness)
    {
        const float across = specularTableColumn(cosine);
        const float down = specularTableRow(roughness);

        SpecularTableTaps taps;
        taps.mLeft = uint(across);
        taps.mTop = uint(down);
        taps.mRight = min(taps.mLeft + 1u, SPECULAR_TABLE_SIZE - 1u);
        taps.mBottom = min(taps.mTop + 1u, SPECULAR_TABLE_SIZE - 1u);
        taps.mAcross = across - float(taps.mLeft);
        taps.mDown = down - float(taps.mTop);
        return taps;
    }

    /// The four nodes `taps` names blended, along the cosine and then along the roughness.
    RTX_SHADER vec2 specularTableBlend(
        SpecularTableTaps taps, vec2 leftTop, vec2 rightTop, vec2 leftBottom, vec2 rightBottom)
    {
        return (leftTop * (1.0f - taps.mAcross) + rightTop * taps.mAcross) * (1.0f - taps.mDown)
            + (leftBottom * (1.0f - taps.mAcross) + rightBottom * taps.mAcross) * taps.mDown;
    }

    /// The perceptual roughness of a Blinn-Phong exponent, which a classic specular map paints as
    /// its alpha times 255. Walter et al. 2007 match a Beckmann lobe to a Phong lobe of the same
    /// width at `alpha = sqrt(2 / (n + 2))`, and GGX's alpha is taken as Beckmann's, the convention
    /// Karis's notes use; the roughness is that alpha's root (`ggxAlpha`). **An approximation**, and
    /// stated as one: no microfacet lobe is a Phong lobe, and this matches the two near the peak.
    RTX_SHADER float roughnessOfExponent(float exponent)
    {
        return sqrt(sqrt(2.0f / (exponent + 2.0f)));
    }

    /// What of the indirect light a surface of `albedo` sends back from under an occlusion map's
    /// `visibility`, per channel: Jimenez et al. 2016's fit to the light that bounces inside what the map
    /// occludes, in the form Filament writes on a desktop (`gtaoMultiBounce`). No ray stands for that light,
    /// since a ray meets the mesh and not the relief the map is of, so a bright crack is not a grey one.
    ///
    /// **Held to one**, which Filament's is not: its coefficients sum to `0.9996 + 0.0005 * albedo`, so an
    /// open surface over an albedo of 0.8 would make light.
    RTX_SHADER float indirectVisibility(float visibility, float albedo)
    {
        const float a = 2.0404f * albedo - 0.3324f;
        const float b = -4.7951f * albedo + 0.6417f;
        const float c = 2.7552f * albedo + 0.6903f;
        return min(max(visibility, ((visibility * a + b) * visibility + c) * visibility), 1.0f);
    }

    /// What of the indirect light a lobe of GGX `alpha` reflects toward an eye at `toEye`, the cosine, comes back
    /// from under an occlusion map's `visibility`: Lagarde and de Rousiers' fit ("Moving Frostbite to PBR", 2014),
    /// `(n.v + ao)^(2^(-16 alpha - 1)) - 1 + ao`, held to the unit, as Filament (`SpecularAO_Lagarde`) and Unity's
    /// HDRP (`GetSpecularOcclusionFromAmbientOcclusion`) take a material's own occlusion on its reflections.
    ///
    /// **A rough lobe is occluded as the diffuse half is, and a sharp one by where the eye looks from**: the exponent
    /// falls from a half toward nought with the roughness, and the power with it toward one, which leaves the
    /// visibility; a sharp lobe reflects one direction, out of a crack where the eye looks straight in and into its
    /// wall where the eye grazes. A visibility of one occludes nothing and one of nought everything, at every cosine
    /// and roughness.
    RTX_SHADER float specularOcclusion(float toEye, float visibility, float alpha)
    {
        return clamp(pow(toEye + visibility, exp2(-16.0f * alpha - 1.0f)) - 1.0f + visibility, 0.0f, 1.0f);
    }

    /// GGX's alpha for a perceptual roughness: its square, the roughness a map paints being
    /// perceptually linear — glTF 2.0 and Filament. Held at `ROUGHNESS_FLOOR`.
    RTX_SHADER float ggxAlpha(float roughness)
    {
        const float held = max(roughness, ROUGHNESS_FLOOR);
        return held * held;
    }

    /// The GGX (Trowbridge-Reitz) distribution of microfacet normals, per steradian: how much of the
    /// surface faces a half vector `cosine` off the normal. Normalised so that its projection onto
    /// the macrosurface, `D (n.h)`, integrates to one over the hemisphere.
    RTX_SHADER float ggxDistribution(float alpha, float cosine)
    {
        const float squared = alpha * alpha;
        const float denominator = cosine * cosine * (squared - 1.0f) + 1.0f;
        return squared * INV_PI / (denominator * denominator);
    }

    /// Smith's height-correlated masking and shadowing over the Cook-Torrance denominator,
    /// `G2 / (4 (n.v) (n.l))`, which is the form every lobe evaluation multiplies by: Heitz 2014, as
    /// Filament writes it. Symmetric in its two cosines, which is the lobe's reciprocity.
    RTX_SHADER float smithVisibility(float alpha, float toEye, float toLight)
    {
        const float squared = alpha * alpha;
        const float eye = toLight * sqrt(toEye * toEye * (1.0f - squared) + squared);
        const float light = toEye * sqrt(toLight * toLight * (1.0f - squared) + squared);
        return 0.5f / (eye + light);
    }

    /// What share of the facets the eye sees also see the light: Smith's height-correlated `G2 / G1`,
    /// at most one. **All of the lobe that a draw from `visibleNormal` leaves in its weight, the
    /// Fresnel term apart**: the draw's density over the light direction is `G1 D / (4 (n.v))`, and
    /// against `F D V (n.l)` the distribution, the reflection's Jacobian and the eye's `G1` cancel.
    ///
    /// Divided out by hand rather than taken as that quotient: `smithVisibility` times
    /// `4 (n.v) (n.l)` is `G2`, Smith's `G1` is `2 (n.v) / ((n.v) + a(v))`, and the quotient is
    /// `(n.l) ((n.v) + a(v)) / ((n.l) a(v) + (n.v) a(l))` for `a(c) = sqrt(c² (1 - α²) + α²)`, which
    /// divides by nothing that vanishes while the light is above the surface.
    RTX_SHADER float smithShadowingGivenMasking(float alpha, float toEye, float toLight)
    {
        const float squared = alpha * alpha;
        const float eye = sqrt(toEye * toEye * (1.0f - squared) + squared);
        const float light = sqrt(toLight * toLight * (1.0f - squared) + squared);
        return toLight * (toEye + eye) / (toLight * eye + toEye * light);
    }

    /// A microfacet normal drawn in proportion to how much of the surface the eye sees facing it —
    /// GGX's visible normals, `G1 max(v.h, 0) D(h) / (n.v)` — in the lobe's own frame, with the
    /// macrosurface normal along z: Dupuy and Benyoub 2023's spherical caps.
    ///
    /// **The visible normals, and not the distribution**, because a draw from them leaves
    /// `smithShadowingGivenMasking` in its weight, which is at most one. A draw from `D` leaves
    /// `(v.h) / (n.v)` as well, which has no bound toward grazing.
    ///
    /// **The caps are exact for GGX and take no branch.** Stretched by the alpha across the surface,
    /// the lobe is the hemisphere of normals, and the normals an eye sees of a hemisphere are the
    /// eye plus a point drawn evenly on the unit sphere's cap above minus the eye's height,
    /// normalised. Stretched back, that sum is the facet. Heitz 2018 draws the same normals off a
    /// disc it has to warp; the caps were measured up to 39% faster.
    /// @param eye unit, with a positive z.
    /// @param raised in `[0, 1)`: how far down the cap the point stands, by height, from its top.
    /// @param turn the point's azimuth about the normal, as its cosine and its sine.
    /// @param bound what the cap's floor, minus the stretched eye's height, is scaled by: one for
    ///        the visible normals whole, and `boundedCap`'s for a reflection that leaves no draw
    ///        under the horizon it can tell from the eye.
    RTX_SHADER vec3 visibleNormal(vec3 eye, float alpha, float raised, vec2 turn, float bound)
    {
        const vec3 stretched = normalize(vec3(eye[0] * alpha, eye[1] * alpha, eye[2]));
        const float lowest = bound * stretched[2];
        const float height = (1.0f - raised) * (1.0f + lowest) - lowest;
        const float across = sqrt(clamp(1.0f - height * height, 0.0f, 1.0f));
        const vec3 cap = vec3(across * turn[0], across * turn[1], height) + stretched;
        return normalize(vec3(cap[0] * alpha, cap[1] * alpha, cap[2]));
    }

    /// How far up the visible normals' cap a reflection's draws may start, as the share of the
    /// stretched eye's height the cap's floor is scaled by: Eto and Tokuyoshi, *Bounded VNDF Sampling
    /// for Smith–GGX Reflections* (2023), equation 5, `k = (1 - a²) s² / (s² + a² z²)` with
    /// `s = 1 + |eye.xy|` and `a` the alpha held to one. Under it every facet reflects the eye below
    /// the horizon, a draw that weighs nought, and the spherical caps drew it at grazing.
    RTX_SHADER float boundedCap(vec3 eye, float alpha)
    {
        const float a = clamp(alpha, 0.0f, 1.0f);
        const float s = 1.0f + sqrt(eye[0] * eye[0] + eye[1] * eye[1]);
        const float a2 = a * a;
        const float s2 = s * s;
        return (1.0f - a2) * s2 / (s2 + a2 * eye[2] * eye[2]);
    }

    /// What a reflection drawn under `boundedCap`'s `bound` weighs against one drawn from the whole
    /// cap: their densities' ratio, `(k z + t) / (z + t)` with `t = |(α eye.xy, eye.z)|` — the
    /// paper's equation 8 over Dupuy and Benyoub's for the same reflection. Under one, since the
    /// bounded cap spends no draw where the whole one spent a draw of weight nought.
    RTX_SHADER float boundedWeight(vec3 eye, float alpha, float bound)
    {
        const float t = sqrt(alpha * alpha * (eye[0] * eye[0] + eye[1] * eye[1]) + eye[2] * eye[2]);
        return (bound * eye[2] + t) / (eye[2] + t);
    }

    /// The perceptual roughness a field of slopes stands for, whose total variance over both axes is
    /// `slopes`: Beckmann's `alpha` is `sqrt(2) sigma` for a slope deviation of `sigma` along each
    /// axis, so `alpha^2` is the variance of both together, and the roughness is its root,
    /// `ggxAlpha`'s inverse. **An approximation for GGX**, whose slopes have no finite variance: the
    /// two lobes matched by their alpha, as Tokuyoshi and Kaplanyan match them. One quantity however the surface came
    /// by its roughness — a painted map, or water's slopes the cone averaged away — so a lobe is widened the same way
    /// by either.
    RTX_SHADER float slopeRoughness(float slopes)
    {
        return min(sqrt(sqrt(max(slopes, 0.0f))), 1.0f);
    }

    /// The slope variance, both axes together, that unit normals stand for whose mean's squared
    /// length falls short of one by `loss`: what a normal map's level has lost of the normals it
    /// averages (Toksvig, *Mipmapping Normal Maps*, 2005). Read through the von Mises–Fisher lobe
    /// those normals are fitted to (Han et al., *Frequency Domain Normal Map Filtering*, 2007).
    /// **Two approximations**: the lobe's sharpness for a mean of length `r` is Banerjee et al.'s
    /// estimate of the inverse of the Langevin function, `(3r − r³) / (1 − r²)`, and not the
    /// lobe's own, and its slopes spread `1 / sharpness` along each axis only where the lobe is
    /// narrow. Together, `2 loss / (r (2 + loss))` with `r = √(1 − loss)`.
    ///
    /// **In the loss and not the length**, because a mean of normals that agree is one long only to
    /// a float's last place, and that last place, taken to the fourth root a roughness is, is a
    /// lost roughness of two hundredths on every flat map. Nought where the normals agree, to the
    /// bit, and past GGX's widest where they cancel.
    RTX_SHADER float normalSpreadSlopes(float loss)
    {
        const float lost = clamp(loss, 0.0f, 1.0f);
        const float r = max(sqrt(1.0f - lost), 1e-4f);
        return 2.0f * lost / (r * (2.0f + lost));
    }

    /// `roughness` widened by `lost` of slope variance, both axes together: what a footprint
    /// averages of a surface whose normal turns under it, as a mesh's bend or a normal map's spread
    /// (Tokuyoshi and Kaplanyan, *Improved Geometric Specular Antialiasing*, I3D 2019). Independent
    /// slopes' variances add, so `alpha²` takes the lost slopes on and `slopeRoughness` turns the sum
    /// back. **Without the paper's clamp of the added variance at 0.18**: a footprint across a steep
    /// bend roughens the lobe up to GGX's widest, which `slopeRoughness` holds it at, where theirs
    /// stops short of it. **The roughness itself where nothing is lost**, selected and not recomputed, so a
    /// surface that loses nothing keeps the roughness it was painted with to the bit.
    RTX_SHADER float widenedRoughness(float roughness, float lost)
    {
        const float alpha = roughness * roughness;
        return lost > 0.0f ? slopeRoughness(alpha * alpha + lost) : roughness;
    }

    /// How wide, across, the cone is that the lobe's reflected rays fill down to half their peak
    /// density, at normal incidence — or `widest`, where that is narrower.
    ///
    /// **Twice the half vector's angle, on each side of the mirror direction.** Seen square on, the
    /// density of the reflected direction is `D` at the half vector, and `D` falls to half its peak
    /// where `cos²θ (α² - 1) + 1 = √2 α²`: at `tan²θ = α² (√2 - 1) / (1 - √2 α²)`, exactly. So the
    /// cone is four times that angle. Past `α² = 1 / √2` the density never falls to half above the
    /// surface, and the cone is the widest there is.
    RTX_SHADER float ggxConeWidth(float alpha, float widest)
    {
        const float rootTwo = 1.41421356f;
        const float squared = alpha * alpha;
        const float left = 1.0f - rootTwo * squared;
        if (!(left > 0.0f))
            return widest;

        return min(4.0f * atan(alpha * sqrt((rootTwo - 1.0f) / left)), widest);
    }

    /// How wide the cone is that the lobe's refracted rays fill, where `reflected` is
    /// `ggxConeWidth`'s for the same lobe, through a surface of index `ior` against air.
    ///
    /// **Half the bend's share of the reflected cone.** Near square on, a facet tilted by `θ`
    /// deflects a reflection by `2θ` and a refraction by `(1 - n_i / n_t) θ`: `1 - 1 / ior` entering
    /// the denser side, and `ior - 1` in size `leaving` it, which is the larger, because the ray
    /// comes from the side that bends it.
    RTX_SHADER float refractedConeWidth(float reflected, float ior, bool leaving)
    {
        return reflected * 0.5f * (leaving ? ior - 1.0f : 1.0f - 1.0f / ior);
    }

    /// Schlick's weight, `(1 - cosine)^5`: how far the reflectance at a half vector's angle has
    /// climbed from its value at normal incidence toward its value at grazing.
    RTX_SHADER float schlickWeight(float cosine)
    {
        const float away = clamp(1.0f - cosine, 0.0f, 1.0f);
        const float squared = away * away;
        return squared * squared * away;
    }

    /// The reflectance at grazing, from the reflectance at normal incidence's green —
    /// `SPECULAR_EDGE_SCALE` says why it is not one.
    RTX_SHADER float specularEdge(float green)
    {
        return clamp(SPECULAR_EDGE_SCALE * green, 0.0f, 1.0f);
    }

    /// What a mapped normal's light is kept of as the light nears the horizon of the surface the map
    /// was laid on: Conty Estevez, Lecocq and Stein's GGX shadowing ("A Microfacet-Based Shadowing
    /// Function to Solve the Bump Terminator Problem", 2019), as Cycles takes it
    /// (`bump_shadowing_term`), `G = 2c / (c + sqrt(c^2 + a (1 - c^2)))` with `c` the base's cosine
    /// and `a = tan^2(d) / 8` from the angle `d` between the two normals, held to one.
    ///
    /// **Why a ray tracer needs it.** A mapped normal tilts toward a light the surface under it has
    /// all but turned from, and the facets of a coarse solid stop that light with a hard edge where
    /// one of them turns past it: their shadow rays leave into the solid.
    ///
    /// **A factor on the mapped cosine, and not a share of it.** Chiang, Li and Burley's term ("Taming
    /// the Shadow Terminator", 2019) divides the base's cosine by the mapped one, so under a grazing
    /// sun the light fell to nought within a sliver of the mapped terminator and relief went flat, in
    /// hard-edged patches (`docs/research/2026-11-07-bump-terminator.md`).
    ///
    /// One to the bit where the two normals are one, so a surface with no map keeps every light whole:
    /// `a` is then nought and the root is `c`.
    ///
    /// **Normals square or more apart keep what normals just short of square keep.** A replacer's map
    /// paints texels whose own `z` is under nought, so it leans past the base. `a` is one from
    /// `cos^2 d = 1/9` on, where `tan^2(d) / 8` reaches it, which also leaves nothing to divide by
    /// nought; Cycles' answer of nought there stood a hard black patch beside `2c / (c + 1)`. And the
    /// lobe takes it as the diffuse half does, where Cycles softens the diffuse half alone.
    ///
    /// **Held to one**: a cosine so small that its square underflows has a root of nought, and would read two.
    ///
    /// **In two halves, the surface's and a light's**: `a` is the two normals' alone, so a surface makes it once
    /// (`bumpTerminator`) and each of its lights takes it (`bumpShadowingAt`), where one function made it again a
    /// light.
    /// @param baseToMapped the cosine between the two normals.
    RTX_SHADER float bumpTerminator(float baseToMapped)
    {
        const float leaning = baseToMapped * baseToMapped;
        return leaning > 1.0f / 9.0f ? max(0.125f * (1.0f / leaning - 1.0f), 0.0f) : 1.0f;
    }

    /// @param baseToLight the cosine between the light and the normal under the map.
    /// @param terminator the surface's `a` (`bumpTerminator`).
    RTX_SHADER float bumpShadowingAt(float baseToLight, float terminator)
    {
        const float cosine = min(baseToLight, 1.0f);
        const float squared = cosine * cosine;
        const float root = sqrt(squared + terminator * (1.0f - squared));
        return baseToLight > 0.0f ? min(2.0f * cosine / (cosine + root), 1.0f) : 0.0f;
    }

    /// Schlick's Fresnel, from the reflectance at normal incidence to the one at grazing.
    RTX_SHADER float fresnelSchlick(float normal, float edge, float weight)
    {
        return normal + (edge - normal) * weight;
    }

    /// The directional albedo of the lobe, from the table's two integrals at the eye's cosine and
    /// the roughness: `normal` times the share Schlick's weight leaves at normal incidence, and
    /// `edge` times the share it carries to grazing.
    ///
    /// @param climbing the table's first channel, `∫ w D V (n.l) dl` with `w` Schlick's weight.
    /// @param whole its second, `∫ D V (n.l) dl`: the albedo of a lobe that reflects all of what
    ///        reaches it.
    RTX_SHADER float specularAlbedoOf(float normal, float edge, float climbing, float whole)
    {
        return normal * (whole - climbing) + edge * climbing;
    }

    /// What the lobe is scaled by for the energy one scattering event loses: `1 + F0 (1 / E - 1)`,
    /// with `E` the table's `whole`. A single-scattering microfacet lobe drops the light that bounces
    /// between facets before it leaves, which grows with the roughness and is most of a metal's
    /// darkening at the rough end; Kulla and Conty 2017, as Turquin 2019 and Filament fold it into
    /// the one factor.
    RTX_SHADER float specularCompensation(float normal, float whole)
    {
        return 1.0f + normal * (1.0f / whole - 1.0f);
    }

#ifdef RTX_HOST
}
#endif

// What only the shading language reads: the same arithmetic over a colour's three reflectances.
#ifndef RTX_HOST

vec3 fresnelSchlick(vec3 normal, float edge, float weight)
{
    return normal + (vec3(edge) - normal) * weight;
}

vec3 specularAlbedoOf(vec3 normal, float edge, float climbing, float whole)
{
    return normal * (whole - climbing) + edge * climbing;
}

vec3 specularCompensation(vec3 normal, float whole)
{
    return 1.0 + normal * (1.0 / whole - 1.0);
}

vec3 indirectVisibility(float visibility, vec3 albedo)
{
    return vec3(indirectVisibility(visibility, albedo.x), indirectVisibility(visibility, albedo.y),
        indirectVisibility(visibility, albedo.z));
}

#endif

#endif
