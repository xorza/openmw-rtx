#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ESM
{
class ESMReader;
class ESMWriter;

// format 0, saved games only
struct AnimationState
{
    struct ScriptedAnimation
    {
        ScriptedAnimation() = default;

        std::string mGroup;
        float mTime = 0.f;
        bool mAbsolute = false;
        std::uint64_t mLoopCount = 0;
    };

    using ScriptedAnimations = std::vector<ScriptedAnimation>;
    ScriptedAnimations mScriptedAnims;

    bool empty() const;

    void load(ESMReader& esm);
    void save(ESMWriter& esm) const;
};
} // namespace ESM
