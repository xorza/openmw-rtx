#include "playedhost.hpp"

#include <memory>

#include <apps/openmw/mwrender/renderer.hpp>
#include <components/files/configurationmanager.hpp>

#include "rtxrenderer.hpp"
#include "rtxstart.hpp"

namespace MWRender
{
    PlayedHost::PlayedHost(const Files::ConfigurationManager& configuration)
        : mConfiguration(configuration)
    {
    }

    std::unique_ptr<Renderer> PlayedHost::createRenderer(const RendererSpec& spec)
    {
        return startRenderer([&spec] { return std::make_unique<RtxRenderer>(spec); }, mConfiguration.getLogPath());
    }
}
