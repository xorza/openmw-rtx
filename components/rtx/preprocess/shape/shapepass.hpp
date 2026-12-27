#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <osg/Vec3f>

#include <components/contentstore/key.hpp>
#include <components/misc/bytebuffer.hpp>
#include <components/rtx/preprocess/passkit/contentbytes.hpp>
#include <components/rtx/preprocess/passkit/contentcodec.hpp>
#include <components/rtx/preprocess/passkit/contentpass.hpp>
#include <components/rtx/scene/foldedshape.hpp>
#include <components/rtx/shaders/tangent.h>

#include "creasesplit.hpp"
#include "shapefold.hpp"

namespace Rtx
{
    /// What a drawable's triangles come to, as a pass: the reversed twins and pockets folded away
    /// (`ShapeFold`), and then the normals the content smoothed across a hard edge split and the
    /// rest weighed by their faces (`CreaseSplit`) on what survived. One pass and not two, because
    /// the split reads the folded triangles and a key over one input is one entry a cache keeps.
    class ShapePass
    {
    public:
        struct Input
        {
            std::span<const osg::Vec3f> mPositions;

            /// Empty where the drawable names none, which nothing is split for.
            std::span<const osg::Vec3f> mNormals{};

            /// As the drawable named them.
            std::span<const std::uint32_t> mTriangles;

            /// Whether the normals may be split. Not for a mesh that deforms, whose skin or morph
            /// targets are one per vertex the content wrote: a skinned body is round, and no copy
            /// of a vertex would be posed.
            bool mSplits = false;

            /// The faces the drawable's model holds beside it, which the split cuts across and
            /// never writes — `CreaseSplit::Beside`. Empty where nothing stands beside it.
            CreaseSplit::Beside mBeside{};
        };

        struct Output
        {
            /// The triangles the fold kept, in the order they were named, over the vertices the
            /// split left — added ones past the input's.
            std::vector<std::uint32_t>& mKept;

            /// `CreaseSplit::Split`'s two: the normals where any changed, and what each added vertex
            /// copies.
            std::vector<osg::Vec3f>& mNormals;
            std::vector<std::uint32_t>& mSources;

            FoldedShape mShape{};
        };

        static constexpr ContentPassId sPass = ContentPassId::Shape;
        static constexpr std::uint32_t sVersion = 6;

        static void digest(const Input& input, ContentStore::Digest& digest);
        void run(const Input& input, Output& output);

        /// Whether a stored `output` can be `input`'s: whole triangles, every kept corner one of the
        /// input's vertices or an added one, every added vertex a copy of an input's, and normals for
        /// none or for every vertex. What the mesh table writes and reads past a mesh's run where it is
        /// not (`ContentCache::find`).
        static bool fits(const Input& input, const Output& output);

    private:
        /// Made by a `ContentPreprocessor` and by nothing else — `ShapeFold` says why.
        friend class ContentPreprocessor;
        ShapePass() = default;

        ShapeFold mFold;
        CreaseSplit mSplit;
    };

    /// A shape: its three findings in a byte, and in its fourth bit whether the indices are sixteen bits
    /// each, then the kept triangles, the normals as the device's words (`Shaders::packNormal`) and the
    /// added vertices' sources, each a run.
    ///
    /// **Sixteen-bit indices where every vertex is under 65536**, and a normal four bytes and not twelve:
    /// on the PBR profile's shapes, 69.3 MiB of payload came to 29.6. Whole, since the pass hands over its
    /// normals as their words read back (`ShapePass::run`), which every word reads back to
    /// (`aNormalsWordReadsBackToItsDirection`).
    template <>
    struct ContentCodec<ShapePass::Output>
    {
        static void encode(const ShapePass::Output& shape, Misc::ByteBuffer& into)
        {
            const std::uint32_t most = std::max(shape.mKept.empty() ? 0u : std::ranges::max(shape.mKept),
                shape.mSources.empty() ? 0u : std::ranges::max(shape.mSources));
            const bool narrow = most <= 0xffffu;
            ContentBytes::put(into,
                static_cast<std::uint8_t>((shape.mShape.mSheet ? 1u : 0u) | (shape.mShape.mFolded ? 2u : 0u)
                    | (shape.mShape.mPocketed ? 4u : 0u) | (narrow ? 8u : 0u)));
            const auto putIndices = [&](const std::vector<std::uint32_t>& indices) {
                if (!narrow)
                {
                    ContentBytes::putRun(into, std::span<const std::uint32_t>(indices));
                    return;
                }
                ContentBytes::put(into, static_cast<std::uint32_t>(indices.size()));
                for (const std::uint32_t index : indices)
                    ContentBytes::put(into, static_cast<std::uint16_t>(index));
            };
            putIndices(shape.mKept);
            ContentBytes::put(into, static_cast<std::uint32_t>(shape.mNormals.size()));
            for (const osg::Vec3f& normal : shape.mNormals)
                ContentBytes::put(into, Shaders::packNormal(normal));
            putIndices(shape.mSources);
        }

        static bool decode(std::span<const std::byte> from, ShapePass::Output& shape)
        {
            std::uint8_t findings = 0;
            if (!ContentBytes::take(from, findings) || findings > 15u)
                return false;
            const bool narrow = (findings & 8u) != 0;
            const auto takeIndices = [&](std::vector<std::uint32_t>& indices) {
                if (!narrow)
                    return ContentBytes::takeRun(from, indices);
                std::uint32_t count = 0;
                if (!ContentBytes::take(from, count) || from.size() / sizeof(std::uint16_t) < count)
                    return false;
                indices.resize(count);
                for (std::uint32_t& index : indices)
                {
                    std::uint16_t narrowed = 0;
                    ContentBytes::take(from, narrowed);
                    index = narrowed;
                }
                return true;
            };
            std::uint32_t normals = 0;
            if (!takeIndices(shape.mKept) || !ContentBytes::take(from, normals)
                || from.size() / sizeof(std::uint32_t) < normals)
                return false;
            shape.mNormals.resize(normals);
            for (osg::Vec3f& normal : shape.mNormals)
            {
                std::uint32_t word = 0;
                ContentBytes::take(from, word);
                normal = Shaders::unpackNormal(word);
            }
            if (!takeIndices(shape.mSources) || !from.empty())
                return false;

            shape.mShape = FoldedShape{
                .mSheet = (findings & 1u) != 0, .mFolded = (findings & 2u) != 0, .mPocketed = (findings & 4u) != 0
            };
            return true;
        }
    };
}
