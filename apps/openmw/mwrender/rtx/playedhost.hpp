#pragma once

#include <memory>

#include <apps/openmw/engine.hpp>

namespace Files
{
    struct ConfigurationManager;
}

namespace MWRender
{
    class Renderer;
    struct RendererSpec;

    /// **The played game as the engine's host**: the ray tracer or the fatal error box (`startRenderer`), and the
    /// player's own answers for the rest, which are `EngineHost`'s defaults.
    class PlayedHost final : public OMW::EngineHost
    {
    public:
        /// `configuration` outlives the host, and is asked for the log's folder only as the renderer is made: a
        /// program makes its host before it has read its configuration.
        explicit PlayedHost(const Files::ConfigurationManager& configuration);

        std::unique_ptr<Renderer> createRenderer(const RendererSpec& spec) override;

    private:
        const Files::ConfigurationManager& mConfiguration;
    };
}
