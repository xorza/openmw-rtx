#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace RtxTool
{
    /// What a run was of: the build, the card, the shaders and the content, which no two records of an A/B may differ
    /// in but for the shaders a line names.
    struct RunIdentity
    {
        /// The version's description, on one line.
        std::string mBuild;

        /// The card and its driver (`Rtx::Renderer::describeCard`), known once the renderer stands.
        std::string mDevice;

        /// The set the frames ran, by its folder's name, and its digest: two builds of one folder are two sets.
        std::string mShaders;
        std::uint64_t mShadersDigest = 0;

        /// Whether the set is the census's, whose kernels count as they trace.
        bool mCensus = false;

        /// The content files in their order, as the configuration names them.
        std::vector<std::string> mContent;
    };
}
