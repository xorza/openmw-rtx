#pragma once

#include <cstdint>

#include <components/rtx/frame/upscaledframe.hpp>
#include <components/upscaling/upscaling.hpp>

namespace RtxVulkan {
/// Whether the renderer's own filter can run on a chain at its extent (`Rtx::rendererFilters`),
/// which decides whether the chain holds the filter's images at all: its histories and scratch
/// (`DenoiseHistory`) and the frame before's surfaces the filters hold them to
/// (`GBuffer::getHeld`).
///
/// Absent under an upscaler that filters the light itself, where no frame runs the filter: its
/// history, held surfaces and scratch would be bytes a traced pixel that nothing reads. A
/// picture's filter always runs.
enum class RendererFilter : std::uint8_t {
    Runs,
    Absent,
};

/// Whether the renderer's filter can run on the world's chain under `mode`, beside an upscaler
/// that takes `input`: `Rtx::rendererFilters`, the rule a frame's filter is read off too.
constexpr RendererFilter rendererFilterUnder(const Upscaling::Upscale mode, const Rtx::UpscalerInput input) {
    return Rtx::rendererFilters(mode, input) ? RendererFilter::Runs : RendererFilter::Absent;
}
} // namespace RtxVulkan
