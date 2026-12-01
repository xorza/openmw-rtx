#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include <components/rtx/renderer/shaderset.hpp>
#include <components/rtxvulkan/spirv/shaderfolder.hpp>

#include "verbs.hpp"

namespace RtxTool
{
    /// The harness's own folder in the build tree that built it, `RTX_HARNESS_DIR`: its places and
    /// suites, its scripts, its shaders and the driver's caches. Outside any bundle and named by no
    /// install rule, so no package carries the harness. Each folder and file here is the build's
    /// (`RTX_HARNESS_DIR` and its siblings), which names it once.
    std::filesystem::path harnessDirectory();

    /// The places a run can visit, `views.cfg` in the harness's folder.
    std::filesystem::path viewsFile();

    /// The suites, each a list of places in `viewsFile`: `benches.cfg` in the harness's folder.
    std::filesystem::path suitesFile();

    /// The data directory a watched run adds for the keys it answers to, and the played game never
    /// does.
    std::filesystem::path keysDirectory();

    /// What the content `name` is known to meet on a tour, `expected/<name>.cfg` in the harness's folder
    /// (`--expected`), which a remote run carries with the folder.
    std::filesystem::path expectationsFile(std::string_view name);

    /// The shaders `verb` reads, and what holds them: the ones the game compiles in, or one of the harness's
    /// other sets, read from its folder — the same modules compiled again with their source in them where
    /// `source` asks (for a profiler), and with the census where the verb's row asks for it (`VerbPolicy::mShaders`).
    /// `RTX_SPIRV_DIR` says why the source is a set apart. Or the set of a folder the run names, which another
    /// tree's build wrote: a shader candidate with no build of this binary.
    class HarnessShaders
    {
    public:
        /// @param named `--shaders`' folder, or an empty path for the build's own sets.
        /// @throws Rtx::InputError where a folder's set cannot be read, or `named` is asked with `source` or of
        ///         a verb that counts, whose modules a plain set's are not.
        HarnessShaders(Verb verb, bool source, const std::filesystem::path& named);

        /// Pinned: a folder's set points into what this holds.
        HarnessShaders(const HarnessShaders&) = delete;
        HarnessShaders& operator=(const HarnessShaders&) = delete;
        ~HarnessShaders() = default;

        const Rtx::ShaderSet& getSet() const;

        /// The set's name, which its driver cache is named after (`DriverCache`): its folder's.
        std::string_view getName() const { return mName; }

    private:
        std::string mName;
        std::optional<Rtx::ShaderFolder> mFolder;
    };
}
