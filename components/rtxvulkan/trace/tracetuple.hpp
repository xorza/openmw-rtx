#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>

#include <components/rtx/shaders/gbuffer.h>

namespace Rtx
{
    struct TraceSubject;

    /// Which kernel a tile's surfaces ask of a stage (`Shaders::STAGE_CLASS_*`, by value), in the order each asks
    /// more than the one before: neither maps nor a relief, the maps, and a relief, which only a mapped surface
    /// carries.
    enum class StageClass : std::uint8_t
    {
        Plain,
        Maps,
        Relief,
    };

    static_assert(static_cast<std::uint32_t>(StageClass::Plain) == Shaders::STAGE_CLASS_PLAIN);
    static_assert(static_cast<std::uint32_t>(StageClass::Maps) == Shaders::STAGE_CLASS_MAPS);
    static_assert(static_cast<std::uint32_t>(StageClass::Relief) == Shaders::STAGE_CLASS_RELIEF);
    static_assert(static_cast<std::uint32_t>(StageClass::Relief) + 1 == Shaders::STAGE_CLASSES);

    /// What a trace can be told at compile time, and so what keys a kernel: whether it has a sea, and the most a
    /// surface of it asks. Each is only ever less than the whole where the shader's own test already answers no, so
    /// a tuple takes out dead code and never an answer (`lib/variants.glsl`). **A relief without the maps cannot be
    /// stated**: the march reads a normal map, and the class is the invariant, so every table over tuples is dense.
    struct TraceTuple
    {
        bool mSea = true;
        StageClass mClass = StageClass::Relief;

        /// What a frame of `subject` is: its sea (`TraceSubject::mSea`), and its scene's maps and relief, because
        /// which materials a camera's rays meet is not known until they are traced.
        static TraceTuple resolve(const TraceSubject& subject);

        /// The tuple the kernel of a tile of class `kind` runs in a frame of this one: the lesser class.
        constexpr TraceTuple forClass(const StageClass kind) const
        {
            return TraceTuple{ .mSea = mSea, .mClass = std::min(mClass, kind) };
        }

        constexpr bool hasMaps() const { return mClass >= StageClass::Maps; }
        constexpr bool hasRelief() const { return mClass == StageClass::Relief; }

        /// Which of a table's `sCount` entries this tuple is.
        constexpr std::uint32_t index() const
        {
            return (mSea ? Shaders::STAGE_CLASSES : 0u) + static_cast<std::uint32_t>(mClass);
        }

        /// The tuple `index` is the entry of.
        static constexpr TraceTuple at(const std::uint32_t index)
        {
            return TraceTuple{ .mSea = index >= Shaders::STAGE_CLASSES,
                .mClass = static_cast<StageClass>(index % Shaders::STAGE_CLASSES) };
        }

        /// What a capture calls this tuple of `kernel`.
        std::string describe(std::string_view kernel) const;

        static constexpr std::uint32_t sCount = 2 * Shaders::STAGE_CLASSES;

        friend bool operator==(const TraceTuple&, const TraceTuple&) = default;
    };
}
