#include "statereading.hpp"

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <osg/AlphaFunc>
#include <osg/BlendEquation>
#include <osg/BlendFunc>
#include <osg/ColorMask>
#include <osg/CullFace>
#include <osg/GL>
#include <osg/Material>
#include <osg/Matrixf>
#include <osg/Multisample> // IWYU pragma: keep: the multisample enums, which Windows' GL headers lack
#include <osg/ShadeModel>
#include <osg/StateAttribute>
#include <osg/StateSet>
#include <osg/Stencil>
#include <osg/Texture>
#include <osg/Uniform>
#include <osg/Vec4f>

#include <components/rtx/scene/surface.hpp>
#include <components/rtx/shaders/scene.h>
#include <components/sceneutil/material.hpp>
#include <components/sceneutil/texturetype.hpp>
#include <components/sceneutil/util.hpp>

#include "surfacedescription.hpp"

namespace Rtx
{
    namespace
    {
        /// Four of the six modes map one for one: the NIF's emission and ambient-and-diffuse, and the
        /// diffuse and the ambient alone, which an OSG model states. None and specular use the colours
        /// for nothing here: a specular the renderer has not got is nothing.
        VertexColour vertexColourOf(SceneUtil::VertexColorModes mode)
        {
            switch (mode)
            {
                case SceneUtil::VertexColorModes::Emission:
                    return VertexColour::Glow;
                case SceneUtil::VertexColorModes::AmbientAndDiffuse:
                    return VertexColour::Tint;
                case SceneUtil::VertexColorModes::Diffuse:
                    return VertexColour::Diffuse;
                case SceneUtil::VertexColorModes::Ambient:
                    return VertexColour::Ambient;
                case SceneUtil::VertexColorModes::None:
                case SceneUtil::VertexColorModes::Specular:
                    break;
            }

            return VertexColour::None;
        }

        EncodedColour stated(const osg::Vec4f& colour)
        {
            return EncodedColour{ colour.r(), colour.g(), colour.b() };
        }

        /// The role a sampler uniform gives `unit`, or nothing where none names it. The terrain
        /// binds its layers this way — `diffuseMap = 0`, `normalMap = 2` — with no `TextureType`
        /// beside them.
        std::optional<TextureRole> roleBySampler(const osg::StateSet& stateSet, const std::uint32_t unit)
        {
            for (const auto& [name, uniform] : stateSet.getUniformList())
            {
                const osg::Uniform* candidate = uniform.first.get();
                if (candidate == nullptr || candidate->getType() != osg::Uniform::INT)
                    continue;

                std::int32_t bound = -1;
                if (!candidate->get(bound) || std::cmp_not_equal(bound, unit))
                    continue;

                if (const std::optional<TextureRole> role = sTextureRoleNames.named(name))
                    return role;
            }

            return std::nullopt;
        }

        /// How a `BlendFunc` composites. A destination of `ONE` adds, and so does `DST_ALPHA`,
        /// because the frame's alpha is one; a source of `ONE` adds the colour whole.
        BlendKind blendKindOf(const osg::BlendFunc& blend)
        {
            const bool adds
                = blend.getDestination() == osg::BlendFunc::ONE || blend.getDestination() == osg::BlendFunc::DST_ALPHA;
            if (!adds)
                return BlendKind::Over;

            return blend.getSource() == osg::BlendFunc::ONE ? BlendKind::AddWhole : BlendKind::Add;
        }

        /// Whether a `BlendFunc` is one of the four blends `blendKindOf` reads: the four the
        /// shipped files state. Any other — a multiply, `DST_COLOR, ZERO` — composites otherwise.
        bool readsBlend(const osg::BlendFunc& blend)
        {
            const GLenum source = blend.getSource();
            const GLenum destination = blend.getDestination();
            return (source == osg::BlendFunc::SRC_ALPHA
                       && (destination == osg::BlendFunc::ONE_MINUS_SRC_ALPHA || destination == osg::BlendFunc::ONE
                           || destination == osg::BlendFunc::DST_ALPHA))
                || (source == osg::BlendFunc::ONE && destination == osg::BlendFunc::ONE);
        }

        /// What an attribute or a mode is to the reader: carried into the description by the
        /// reader above, of the raster pipeline and not of a surface, which a ray has no use for,
        /// or examined for what the material reports unread.
        enum class StateRole
        {
            Carried,
            Raster,
            Examined,
        };

        /// The role of an attribute type. **Every type OpenSceneGraph has is named**, so a type it
        /// adds stops the build until someone decides it.
        StateRole roleOf(const osg::StateAttribute::Type type)
        {
            // The loader's own type, past OpenSceneGraph's: the role a unit is bound as, which the
            // texture loop reads.
            if (type == SceneUtil::TextureType::AttributeType)
                return StateRole::Carried;

            switch (type)
            {
                case osg::StateAttribute::TEXTURE:
                case osg::StateAttribute::MATERIAL:
                case osg::StateAttribute::ALPHAFUNC:
                    return StateRole::Carried;

                // **The winding a mirror turns round**: `SceneUtil::attach` states a clockwise front over a left body
                // part it builds under a scale of minus one, which traversal, reading the winding in the mesh, already
                // shows the right face of. A content file's own clockwise front looks the same from here, and the
                // placement carries it (`Shading::mClockwise`).
                case osg::StateAttribute::FRONTFACE:
                // Lines or points in place of the faces, which leave the placement out where a ray has no width to
                // meet (`Shading::mLines`).
                case osg::StateAttribute::POLYGONMODE:
                // Of the raster pipeline: what is written where, in what order, through what
                // program, at what precision. A ray meets the surface whatever these say.
                case osg::StateAttribute::DEPTH:
                case osg::StateAttribute::POLYGONOFFSET:
                case osg::StateAttribute::PROGRAM:
                case osg::StateAttribute::LIGHTMODEL:
                case osg::StateAttribute::TEXENVFILTER:
                case osg::StateAttribute::MULTISAMPLE:
                case osg::StateAttribute::ANTIALIAS:
                case osg::StateAttribute::HINT:
                case osg::StateAttribute::VIEWPORT:
                case osg::StateAttribute::SCISSOR:
                case osg::StateAttribute::VIEWPORTINDEXED:
                case osg::StateAttribute::SCISSORINDEXED:
                case osg::StateAttribute::DEPTHRANGEINDEXED:
                case osg::StateAttribute::CLIPCONTROL:
                case osg::StateAttribute::CLAMPCOLOR:
                case osg::StateAttribute::SAMPLEMASKI:
                case osg::StateAttribute::PRIMITIVERESTARTINDEX:
                case osg::StateAttribute::FRAME_BUFFER_OBJECT:
                case osg::StateAttribute::UNIFORMBUFFERBINDING:
                case osg::StateAttribute::TRANSFORMFEEDBACKBUFFERBINDING:
                case osg::StateAttribute::ATOMICCOUNTERBUFFERBINDING:
                case osg::StateAttribute::SHADERSTORAGEBUFFERBINDING:
                case osg::StateAttribute::INDIRECTDRAWBUFFERBINDING:
                case osg::StateAttribute::BINDIMAGETEXTURE:
                case osg::StateAttribute::SAMPLER:
                case osg::StateAttribute::PATCH_PARAMETER:
                case osg::StateAttribute::VERTEX_ATTRIB_DIVISOR:
                case osg::StateAttribute::VALIDATOR:
                case osg::StateAttribute::VIEWMATRIXEXTRACTOR:
                case osg::StateAttribute::CAPABILITY:
                    return StateRole::Raster;

                case osg::StateAttribute::BLENDFUNC:
                case osg::StateAttribute::BLENDEQUATION:
                case osg::StateAttribute::CULLFACE:
                case osg::StateAttribute::COLORMASK:
                case osg::StateAttribute::SHADEMODEL:
                case osg::StateAttribute::FOG:
                case osg::StateAttribute::STENCIL:
                case osg::StateAttribute::TEXENV:
                case osg::StateAttribute::TEXGEN:
                case osg::StateAttribute::TEXMAT:
                // Facts of a surface the trace has no rule for: lights bound by hand, line and
                // point sizes, stipples, logic operations, colour tables and matrices, clip planes,
                // the fixed-function programs and the vendors' extensions.
                case osg::StateAttribute::LIGHT:
                case osg::StateAttribute::POINT:
                case osg::StateAttribute::POINTSPRITE:
                case osg::StateAttribute::LINEWIDTH:
                case osg::StateAttribute::LINESTIPPLE:
                case osg::StateAttribute::POLYGONSTIPPLE:
                case osg::StateAttribute::LOGICOP:
                case osg::StateAttribute::COLORTABLE:
                case osg::StateAttribute::COLORMATRIX:
                case osg::StateAttribute::BLENDCOLOR:
                case osg::StateAttribute::CLIPPLANE:
                case osg::StateAttribute::VERTEXPROGRAM:
                case osg::StateAttribute::FRAGMENTPROGRAM:
                case osg::StateAttribute::OSGNV_PARAMETER_BLOCK:
                case osg::StateAttribute::OSGNVEXT_TEXTURE_SHADER:
                case osg::StateAttribute::OSGNVEXT_VERTEX_PROGRAM:
                case osg::StateAttribute::OSGNVEXT_REGISTER_COMBINERS:
                case osg::StateAttribute::OSGNVCG_PROGRAM:
                case osg::StateAttribute::OSGNVSLANG_PROGRAM:
                case osg::StateAttribute::OSGNVPARSE_PROGRAM_PARSER:
                    return StateRole::Examined;
            }

            // A type past OpenSceneGraph's own that is not the loader's either.
            return StateRole::Examined;
        }

        /// The role of a mode: the ones the reader carries, the ones the loader and the scene set
        /// for the raster pipeline alone, and every other examined.
        StateRole roleOf(const osg::StateAttribute::GLMode mode)
        {
            switch (mode)
            {
                case GL_BLEND:
                case GL_CULL_FACE:
                case GL_ALPHA_TEST:
                    return StateRole::Carried;
                case GL_DEPTH_TEST:
                case GL_POLYGON_OFFSET_FILL:
                case GL_POLYGON_OFFSET_LINE:
                case GL_POLYGON_OFFSET_POINT:
                case GL_LIGHTING:
                case GL_NORMALIZE:
                case GL_RESCALE_NORMAL:
                case GL_MULTISAMPLE_ARB:
                case GL_SAMPLE_ALPHA_TO_COVERAGE_ARB:
                // Its test is the stencil attribute's to judge, which states the function; enabled with
                // none, the test is OpenGL's default, which passes everywhere.
                case GL_STENCIL_TEST:
                    return StateRole::Raster;
                default:
                    return StateRole::Examined;
            }
        }

        /// What one attribute of a state set says that this reader does not carry: nothing for a
        /// carried or a raster one, and for an examined one whatever the material reports unread.
        void readAttribute(const osg::StateAttribute& attribute, SurfaceDescription& material)
        {
            if (roleOf(attribute.getType()) != StateRole::Examined)
                return;

            switch (attribute.getType())
            {
                case osg::StateAttribute::BLENDFUNC:
                    material.markUnread(
                        UnreadState::BlendPair, !readsBlend(static_cast<const osg::BlendFunc&>(attribute)));
                    return;
                case osg::StateAttribute::BLENDEQUATION:
                    material.markUnread(UnreadState::BlendEquation,
                        static_cast<const osg::BlendEquation&>(attribute).getEquationRGB()
                            != osg::BlendEquation::FUNC_ADD);
                    return;
                case osg::StateAttribute::CULLFACE:
                    material.markUnread(UnreadState::CulledFront,
                        static_cast<const osg::CullFace&>(attribute).getMode() != osg::CullFace::BACK);
                    return;
                case osg::StateAttribute::COLORMASK:
                {
                    const auto& mask = static_cast<const osg::ColorMask&>(attribute);
                    material.markUnread(
                        UnreadState::ColourMask, !mask.getRedMask() || !mask.getGreenMask() || !mask.getBlueMask());
                    return;
                }
                case osg::StateAttribute::SHADEMODEL:
                    material.markUnread(UnreadState::FlatShading,
                        static_cast<const osg::ShadeModel&>(attribute).getMode() == osg::ShadeModel::FLAT);
                    return;
                // Its mode says whether it fogs (`readMode`): attached with the mode off, it fogs nothing.
                case osg::StateAttribute::FOG:
                    return;
                case osg::StateAttribute::STENCIL:
                    // **A test that passes everywhere is no state**: it rejects no fragment, and what it writes
                    // matters only to a surface whose own test reads the buffer, which that test's function says.
                    // The repack's storm atronach enables one at `ALWAYS` keeping every value, for its draw mode.
                    material.markUnread(UnreadState::Stencil,
                        static_cast<const osg::Stencil&>(attribute).getFunction() != osg::Stencil::ALWAYS);
                    return;
                case osg::StateAttribute::TEXENV:
                case osg::StateAttribute::TEXGEN:
                case osg::StateAttribute::TEXMAT:
                    material.markUnread(UnreadState::TextureState, true);
                    return;
                default:
                    material.markUnread(UnreadState::Unknown, true);
                    return;
            }
        }

        /// The same for a mode, by what `value` turns on.
        void readMode(const osg::StateAttribute::GLMode mode, const osg::StateAttribute::GLModeValue value,
            SurfaceDescription& material)
        {
            if (roleOf(mode) != StateRole::Examined)
                return;

            switch (mode)
            {
                case GL_FOG:
                    material.markUnread(UnreadState::Fog, (value & osg::StateAttribute::ON) != 0);
                    return;
                default:
                    material.markUnread(UnreadState::Unknown, true);
                    return;
            }
        }

        void readColours(const osg::StateAttribute& attribute, SurfaceDescription& material)
        {
            if (const auto* own = dynamic_cast<const SceneUtil::Material*>(&attribute))
            {
                const osg::Vec4f diffuse = own->getDiffuse();
                const SceneUtil::VertexColorModes mode = own->getVertexColorMode();

                // Under these two the rasterizer's diffuse is the vertex colour whole, its alpha
                // with it (`getDiffuseColor`), and the mesh reader reads every vertex alpha as one.
                const bool vertexDiffuse = mode == SceneUtil::VertexColorModes::AmbientAndDiffuse
                    || mode == SceneUtil::VertexColorModes::Diffuse;

                material.mDiffuseColour = stated(diffuse);
                material.mOpacity = vertexDiffuse ? 1.0f : diffuse.a();
                material.mAmbientColour = stated(own->getAmbient());
                material.mEmissiveColour = stated(own->getEmission());
                material.mEmissiveMult = own->getEmissiveMultiplier();
                material.mVertexColour = vertexColourOf(mode);
                return;
            }

            // A state set assembled by hand rather than loaded — the character doll's default
            // material — carries OpenSceneGraph's own, which has no emissive multiplier and no
            // vertex-colour mode of the content's kind.
            if (const auto* plain = dynamic_cast<const osg::Material*>(&attribute))
            {
                const osg::Vec4f diffuse = plain->getDiffuse(osg::Material::FRONT);
                material.mDiffuseColour = stated(diffuse);
                material.mOpacity = diffuse.a();
                material.mAmbientColour = stated(plain->getAmbient(osg::Material::FRONT));
                material.mEmissiveColour = stated(plain->getEmission(osg::Material::FRONT));
            }
        }

        /// Every texture unit's matrix `stateSet` states (`texMat<unit>`), each under its own lock: what
        /// `NifOsg::UVController` writes for the units that read the set it animates.
        void readTransforms(const osg::StateSet& stateSet, SurfaceDescription& material, SurfaceLocks& locks)
        {
            constexpr std::string_view prefix = "texMat";
            const osg::StateSet::UniformList& uniforms = stateSet.getUniformList();
            for (auto at = uniforms.lower_bound(std::string(prefix));
                at != uniforms.end() && std::string_view(at->first).starts_with(prefix); ++at)
            {
                const std::string_view digits = std::string_view(at->first).substr(prefix.size());
                std::uint32_t unit = 0;
                const auto [past, failed] = std::from_chars(digits.data(), digits.data() + digits.size(), unit);
                if (failed != std::errc() || past != digits.data() + digits.size() || unit >= Shaders::MATERIAL_UNITS
                    || !SurfaceLocks::takes(locks.mTextureMatrices[unit], at->second.second))
                    continue;

                osg::Matrixf transform;
                if (!at->second.first->get(transform))
                    continue;

                // The matrix `NifOsg::UVController` builds: scaled about the middle of the texture and
                // then offset, `(p - o) * s + o + t` with `o` at a half. Undone here to the two numbers
                // it was built from, which are what a renderer that samples rather than binds wants.
                const float scaleU = transform(0, 0);
                const float scaleV = transform(1, 1);
                material.mUnitTransforms[unit] = UnitTransform{
                    .mScale = osg::Vec2f(scaleU, scaleV),
                    .mOffset
                    = osg::Vec2f(transform(3, 0) - 0.5f * (1.0f - scaleU), transform(3, 1) - 0.5f * (1.0f - scaleV)),
                };
            }
        }
    }

    bool SurfaceLocks::takesTexture(const TextureRole role, const osg::StateAttribute::OverrideValue flags)
    {
        const std::uint32_t bit = 1u << static_cast<std::uint32_t>(role);
        bool lock = (mTextures & bit) != 0;
        const bool taken = takes(lock, flags);
        if (lock)
            mTextures |= bit;
        return taken;
    }

    bool describeStateSet(const osg::StateSet& stateSet, SurfaceDescription& material)
    {
        SurfaceLocks locks;
        return describeStateSet(stateSet, material, locks);
    }

    bool describeStateSet(const osg::StateSet& stateSet, SurfaceDescription& material, SurfaceLocks& locks)
    {
        bool said = false;

        if (const osg::StateSet::RefAttributePair* colours = stateSet.getAttributePair(osg::StateAttribute::MATERIAL))
        {
            if (SurfaceLocks::takes(locks.mMaterial, colours->second))
                readColours(*colours->first, material);
            said = true;
        }

        // **No unit past the last a material names** (`Shaders::MATERIAL_UNITS`), whose map no row could say where to
        // read: `NifOsg` binds the texturing property's maps and their companions from unit nought, and no installed
        // shape binds more than six (`docs/research/2026-11-28-texture-coordinate-sets.md`).
        const osg::StateSet::TextureAttributeList& units = stateSet.getTextureAttributeList();
        for (std::uint32_t unit = 0; unit < units.size() && unit < Shaders::MATERIAL_UNITS; ++unit)
        {
            const osg::StateSet::RefAttributePair* pair
                = stateSet.getTextureAttributePair(unit, osg::StateAttribute::TEXTURE);
            const osg::Texture* texture = pair != nullptr ? pair->first->asTexture() : nullptr;
            if (texture == nullptr)
                continue;

            // **A unit nothing names is not a surface's**, whatever the shader visitor makes of unit nought. Every
            // loader names what it binds (`NifOsg` with a `TextureType`, the terrain with a sampler uniform), and the
            // hand-built state sets that do not are the rasterizer's own effects: the water's ripple particles, the
            // sky's dome. The one such picture both renderers draw, the rain, is named where it is built.
            std::optional<TextureRole> role
                = sTextureRoleNames.named(SceneUtil::getTextureType(stateSet, *texture, unit));
            if (!role.has_value())
                role = roleBySampler(stateSet, unit);
            if (!role.has_value())
                continue;

            said = true;

            const SurfaceMap map = mapOf(*role);
            if (!locks.takesTexture(*role, pair->second))
                continue;

            material.setTexture(map, texture);
            material.mUnits[static_cast<std::size_t>(map)] = static_cast<std::uint8_t>(unit);
            if (map == SurfaceMap::Normal)
                material.mNormalHeight = *role == TextureRole::NormalHeight && texture->getImage(0) != nullptr
                    && carriesHeight(*texture->getImage(0));
        }

        // **The alpha test, its reference from wherever the visitor left it.** `Shader::ShaderVisitor` replaces the
        // attribute with a `RemovedAlphaFunc` of the same function at a default threshold and carries the real one in a
        // uniform, so the uniform is asked first and the attribute answers where no visitor has run. The function is
        // OpenGL's set of sides past `GL_NEVER`: `ALWAYS` is no test at all, which is what the scene root wears.
        if (const osg::StateSet::RefAttributePair* tested = stateSet.getAttributePair(osg::StateAttribute::ALPHAFUNC);
            tested != nullptr && SurfaceLocks::takes(locks.mAlphaFunc, tested->second))
        {
            const auto* alpha = static_cast<const osg::AlphaFunc*>(tested->first.get());
            float reference = alpha->getReferenceValue();
            if (const osg::StateSet::RefUniformPair* carried = findUniform(stateSet, "alphaRef"))
                carried->first->get(reference);

            // A test that cuts nothing is no test, and is one value whatever its reference: two
            // surfaces that differ in nothing else are one material.
            static_assert(osg::AlphaFunc::ALWAYS - osg::AlphaFunc::NEVER == Shaders::ALPHA_PASSES_ALL);
            const AlphaTest stated{
                .mReference = reference,
                .mPasses = static_cast<std::uint32_t>(alpha->getFunction() - osg::AlphaFunc::NEVER),
            };
            material.mAlphaTest = stated.cuts() ? stated : AlphaTest{};
            if (material.mAlphaMode != AlphaMode::Blend)
                material.mAlphaMode = material.mAlphaTest.cuts() ? AlphaMode::Cutout : AlphaMode::Opaque;
        }

        // Blending wins over testing, and the threshold survives for a renderer that would rather cut.
        // **The mode says whether the surface blends and the function how, each under its own lock**, as OpenGL
        // keeps the two: a function attached with its mode off (`setAttributeAndModes(function, OFF)`, a parent's way
        // of turning a subgraph's blending off) blends nothing, and read by its presence it blended.
        if (const osg::StateSet::RefAttributePair* blended = stateSet.getAttributePair(osg::StateAttribute::BLENDFUNC);
            blended != nullptr && SurfaceLocks::takes(locks.mBlendFunction, blended->second))
            material.mBlend = blendKindOf(*static_cast<const osg::BlendFunc*>(blended->first.get()));
        if (const osg::StateAttribute::GLModeValue blend = stateSet.getMode(GL_BLEND);
            blend != osg::StateAttribute::INHERIT && SurfaceLocks::takes(locks.mBlend, blend))
            material.mAlphaMode = (blend & osg::StateAttribute::ON) ? AlphaMode::Blend
                : material.mAlphaTest.cuts()                        ? AlphaMode::Cutout
                                                                    : AlphaMode::Opaque;

        // Only ever off by the content: a stencil property drawing both faces, or a material file's
        // two-sided flag. The scene root turns it on for everything under it.
        if (const osg::StateAttribute::GLModeValue cull = stateSet.getMode(GL_CULL_FACE);
            cull != osg::StateAttribute::INHERIT && SurfaceLocks::takes(locks.mCull, cull))
            material.mTwoSided = (cull & osg::StateAttribute::ON) == 0;

        // What `NifOsg::AlphaController` animates. `MWRender::TransparencyUpdater` writes the same
        // name beside `actorFade` to fade a whole actor, which is not the surface's own opacity and
        // is read by the walk as a fade instead.
        if (const osg::StateSet::RefUniformPair* animated = findUniform(stateSet, "alpha"))
            if (findUniform(stateSet, "actorFade") == nullptr && SurfaceLocks::takes(locks.mAlpha, animated->second))
                animated->first->get(material.mOpacity);

        // What `NifOsg` sets white under a `NiTextureEffect` and `SceneUtil::GlowUpdater` sets to
        // the enchantment's colour. Read on its own lock rather than the texture's, because the
        // glow updater rewrites the texture every frame and the colour once.
        if (const osg::StateSet::RefUniformPair* tint = findUniform(stateSet, "envMapColor"))
            if (SurfaceLocks::takes(locks.mEnvironmentColour, tint->second))
            {
                osg::Vec4f colour;
                if (tint->first->get(colour))
                    material.mEnvironmentColour = stated(colour);
            }

        // What `NifOsg` hands the rasterizer beside a bump map: how it moves the environment map, and how it dims it.
        if (const osg::StateSet::RefUniformPair* matrix = findUniform(stateSet, "bumpMapMatrix"))
            if (SurfaceLocks::takes(locks.mBumpMatrix, matrix->second))
            {
                osg::Matrix2 read;
                if (matrix->first->get(read))
                    material.mBumpMatrix = osg::Vec4f(read(0, 0), read(0, 1), read(1, 0), read(1, 1));
            }
        if (const osg::StateSet::RefUniformPair* luma = findUniform(stateSet, "envMapLumaBias"))
            if (SurfaceLocks::takes(locks.mBumpLuma, luma->second))
                luma->first->get(material.mBumpLuma);

        // The ambient the game overrides for a magic effect — `SceneUtil::configureSunAmbientOverride`.
        if (const osg::StateSet::RefUniformPair* ambient = findUniform(stateSet, "sun.ambient"))
            if (SurfaceLocks::takes(locks.mAmbientOverride, ambient->second))
            {
                osg::Vec4f colour;
                if (ambient->first->get(colour))
                    material.mAmbientOverride = stated(colour);
            }

        readTransforms(stateSet, material, locks);

        // **Whatever else the state set states**, every attribute and mode, each carried, of the
        // raster pipeline, or unread.
        for (const auto& [type, attribute] : stateSet.getAttributeList())
            readAttribute(*attribute.first, material);
        for (const osg::StateSet::AttributeList& unit : units)
            for (const auto& [type, attribute] : unit)
                readAttribute(*attribute.first, material);
        for (const auto& [mode, value] : stateSet.getModeList())
            readMode(mode, value, material);

        return said;
    }

    bool describesAnything(const osg::StateSet& stateSet)
    {
        // A texture or a uniform whatever it is: the reader reads several by name, and a key that
        // takes one too many costs a material read twice, where one too few is a material wrong.
        if (!stateSet.getTextureAttributeList().empty() || !stateSet.getTextureModeList().empty()
            || !stateSet.getUniformList().empty())
            return true;

        for (const auto& [type, attribute] : stateSet.getAttributeList())
            if (roleOf(attribute.first->getType()) != StateRole::Raster)
                return true;
        for (const auto& [mode, value] : stateSet.getModeList())
            if (roleOf(mode) != StateRole::Raster)
                return true;

        return false;
    }

    const osg::StateSet::RefUniformPair* findUniform(const osg::StateSet& stateSet, std::string_view name)
    {
        for (const auto& [held, uniform] : stateSet.getUniformList())
            if (held == name)
                return &uniform;

        return nullptr;
    }
}
