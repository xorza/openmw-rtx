#include "tracemedia.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <components/measures/worldposition.hpp>
#include <components/rtx/scene/scenedesc.hpp>
#include <components/rtx/world/wavecascade.hpp>
#include <components/rtxvulkan/pipeline/dispatch.hpp>
#include <components/rtxvulkan/scene/devicescene.hpp>
#include <components/rtxvulkan/shaders/shared/bindings.h>

#include "tracesubject.hpp"

namespace RtxVulkan {
TraceMedia::TraceMedia(const Device& device, const Rtx::FogField fog)
    : mWaves(device)
    , mRipples(device)
    , mFog(device, fog) {}

void TraceMedia::bindInto(DescriptorWrites& writes) const {
    std::array<VkDescriptorImageInfo, Rtx::Shaders::WAVE_CASCADES> surfaces{};
    std::array<VkDescriptorImageInfo, Rtx::Shaders::WAVE_CASCADES> curvatures{};
    for (std::size_t cascade = 0; cascade < Rtx::Shaders::WAVE_CASCADES; ++cascade) {
        const VkSampler sampler = mWaves.getSampler();
        surfaces[cascade] = mWaves.getSurface(cascade).describeSampled(sampler);
        curvatures[cascade] = mWaves.getCurvature(cascade).describeSampled(sampler);
    }
    writes.images(Shaders::BIND_WAVE_SURFACE, surfaces);
    writes.images(Shaders::BIND_WAVE_CURVATURE, curvatures);

    writes.image(
        Shaders::BIND_FOG_FIELD,
        mFog.getField().describeSampled(mFog.getSampler(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
    );

    writes.image(Shaders::BIND_RIPPLE_SURFACE, mRipples.getSurface().describeSampled(mRipples.getSampler()));
    writes.image(Shaders::BIND_RIPPLE_CURVATURE, mRipples.getCurvature().describeSampled(mRipples.getSampler()));
}

void TraceMedia::describeFrame(const Rtx::SceneOrigin& origin, Rtx::Shaders::VisibilityConstants& described) const {
    for (std::size_t cascade = 0; cascade < Rtx::Shaders::WAVE_CASCADES; ++cascade) {
        described.mWaveExtent[cascade] = mWaves.getExtent(cascade);
        described.mWaveAnchor[cascade] = Rtx::waveAnchor(origin, described.mSeaHeading, mWaves.getExtent(cascade));
        described.mWaveTexelLevel[cascade] = std::log2(mWaves.getTexel(cascade));
    }

    described.mWaveSlope = mWaves.getSlope();

    const Rtx::WaveCurvature& curvature = mWaves.getMoments();
    described.mWaveCurvature = curvature.mWhole;
    std::ranges::copy(curvature.mResolved, std::begin(described.mWaveResolved));
}

void TraceMedia::keepRipples(const Rtx::SceneDesc& scene) {
    mImpulses.assign(scene.ripples().begin(), scene.ripples().end());
}

void TraceMedia::stepRipples(
    const VkCommandBuffer commands,
    Uploads& uploads,
    const FrameSlot slot,
    const glm::dvec2& eye,
    const double waterSeconds,
    GpuTimer* const timer
) {
    mRipples.record(
        commands,
        RipplePass::Frame{ .mUploads = uploads,
            .mSlot = slot,
            .mImpulses = mImpulses,
            .mEye = eye,
            .mWaterSeconds = waterSeconds,
            .mTimer = timer }
    );

    // Spent: what a placement kept is pressed once. A second trace of the same placement would
    // otherwise hand the pass the same footfalls again.
    mImpulses.clear();
}

void TraceMedia::synthesiseSea(const VkCommandBuffer commands, const glm::vec2& seconds, GpuTimer* const timer) {
    if (!mWaves.holds(seconds)) {
        mWaves.record(commands, seconds, timer);
    }
}

void TraceMedia::placeRipples(const Rtx::SceneOrigin& origin, Rtx::Shaders::VisibilityConstants& sampled) const {
    const glm::dvec2 window = mRipples.getOrigin();
    const glm::vec3 begins = origin.about(Measures::WorldPosition(window.x, window.y, 0.0));
    sampled.mRippleOrigin = glm::vec2(begins.x, begins.y);
    sampled.mRippleExtent = RipplePass::getExtent();
}
} // namespace RtxVulkan
