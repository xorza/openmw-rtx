#include "animblendrulesmanager.hpp"

#include <cstdint>
#include <memory>
#include <vector>

#include <osg/Stats>

#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>

#include "cachestats.hpp"
#include "heldbytes.hpp"

namespace Resource {
using AnimBlendRules = SceneUtil::AnimBlendRules;

AnimBlendRulesManager::AnimBlendRulesManager(const VFS::Manager* vfs, CacheBudget& budget)
    : GenericBudgetedResourceManager(vfs, budget) {}

std::shared_ptr<const AnimBlendRules> AnimBlendRulesManager::getRules(
    const VFS::Path::NormalizedView path,
    const VFS::Path::NormalizedView overridePath
) {
    // Note: Providing a non-existing path but an existing overridePath is not supported!
    auto tmpl = loadRules(path);
    if (!tmpl) {
        return nullptr;
    }

    // Cached rules are immutable, so callers without overrides can share them. Only a ruleset with overrides
    // applied needs its own copy.
    if (overridePath.value().empty()) {
        return tmpl;
    }

    auto blendRuleOverrides = loadRules(overridePath);
    if (!blendRuleOverrides) {
        return tmpl;
    }

    // Keep the cached sources referenced for as long as the merged rules live, so the cache doesn't evict and
    // reparse them while actors still use the result.
    struct MergedRules {
        std::shared_ptr<const AnimBlendRules> mBase;
        std::shared_ptr<const AnimBlendRules> mOverrides;
        AnimBlendRules mRules;
    };

    auto merged = std::make_shared<MergedRules>(MergedRules{
        .mBase = tmpl, .mOverrides = blendRuleOverrides, .mRules = *tmpl });
    merged->mRules.addOverrideRules(*blendRuleOverrides);
    return std::shared_ptr<const AnimBlendRules>(merged, &merged->mRules);
}

std::shared_ptr<const AnimBlendRules> AnimBlendRulesManager::loadRules(VFS::Path::NormalizedView path) {
    return mCache->getOrLoad(path.value(), [&] {
        Loaded<std::shared_ptr<const AnimBlendRules>> loaded{ .mValue = AnimBlendRules::fromFile(mVFS, path) };
        if (loaded.mValue != nullptr) {
            const std::vector<AnimBlendRules::BlendRule>& rules = loaded.mValue->getRules();
            loaded.mBytes = sizeof(AnimBlendRules) + rules.capacity() * sizeof(AnimBlendRules::BlendRule);
            for (const AnimBlendRules::BlendRule& rule : rules) {
                loaded.mBytes += textBytes(rule.mFromGroup) + textBytes(rule.mFromKey) + textBytes(rule.mToGroup)
                    + textBytes(rule.mToKey) + textBytes(rule.mEasing);
            }
        }
        return loaded;
    });
}

void AnimBlendRulesManager::reportStats(std::uint32_t frameNumber, osg::Stats* stats) const {
    Resource::reportStats("Blending Rules", frameNumber, mCache->getStats(), *stats);
}

} // namespace Resource
