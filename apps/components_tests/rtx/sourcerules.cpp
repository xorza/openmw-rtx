#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <apps/components_tests/sourcetree/sourcetree.hpp>
#include <components/files/conversion.hpp>
#include <components/rtxvulkan/shaders/shared/counts.h>

namespace TestingOpenMW {
namespace {
const std::filesystem::path sCore = sourceRoot() / "components" / "rtx";
const std::filesystem::path sBackend = sourceRoot() / "components" / "rtxvulkan";
const std::filesystem::path sTests = sourceRoot() / "apps" / "components_tests";

/// Where a quoted `#include` is looked for when the including file's folder does not hold
/// it: the two roots the shader build passes with `-I`.
const std::array<std::filesystem::path, 2> sShaderRoots{ sBackend / "shaders", sCore / "shaders" };

/// **What the ray tracer's sources reach through `#include`**, each file's own includes found once.
class IncludeGraph {
public:
    explicit IncludeGraph(SourceTree& tree)
        : mTree(tree) {}

    /// Every file `file` reaches through `#include`, itself included, by the paths the sources spell: a
    /// quoted one beside the including file or under a shader root, and one in angle brackets from the
    /// source root where it names `apps/`. Not `components/`, which reaches upstream's whole graph and
    /// nothing a rule here asks about.
    std::set<std::filesystem::path> reachedBy(const std::filesystem::path& file) {
        std::set<std::filesystem::path> reached;
        std::vector<std::filesystem::path> pending{ file.lexically_normal() };
        while (!pending.empty()) {
            const std::filesystem::path next = std::move(pending.back());
            pending.pop_back();
            if (!reached.insert(next).second) {
                continue;
            }
            const std::vector<std::filesystem::path>& named = includesOf(next);
            pending.insert(pending.end(), named.begin(), named.end());
        }
        return reached;
    }

private:
    SourceTree& mTree;
    std::map<std::filesystem::path, std::vector<std::filesystem::path>> mIncludes;

    /// The files `file` includes itself, by `reachedBy`'s rules.
    const std::vector<std::filesystem::path>& includesOf(const std::filesystem::path& file) {
        const auto found = mIncludes.find(file);
        if (found != mIncludes.end()) {
            return found->second;
        }

        std::vector<std::filesystem::path> named;
        for (const std::string& line : mTree.linesOf(file)) {
            const std::optional<Included> included = includedBy(line);
            if (!included.has_value()) {
                continue;
            }

            if (included->mQuoted) {
                if (std::filesystem::path beside = file.parent_path() / included->mPath;
                    std::filesystem::exists(beside)) {
                    named.push_back(beside.lexically_normal());
                    continue;
                }
                for (const std::filesystem::path& root : sShaderRoots) {
                    if (std::filesystem::path under = root / included->mPath; std::filesystem::exists(under)) {
                        named.push_back(under.lexically_normal());
                        break;
                    }
                }
            } else if (included->mPath.starts_with("apps/")) {
                if (const std::filesystem::path under = sourceRoot() / included->mPath;
                    std::filesystem::exists(under)) {
                    named.push_back(under.lexically_normal());
                }
            }
        }
        return mIncludes.emplace(file, std::move(named)).first->second;
    }
};

/// The `vkDestroyX(` or `mDestroyX(` call on `code`, as the name called, or nothing.
///
/// By hand and not by `std::regex`, because GCC 16 under AddressSanitizer reads
/// `<regex>`'s own `std::function` as maybe-uninitialized and `-Werror` makes that a
/// build that does not exist.
std::optional<std::string> destroyCallOn(const std::string_view code) {
    for (std::size_t at = code.find("Destroy"); at != std::string_view::npos; at = code.find("Destroy", at + 1)) {
        std::size_t start = 0;
        if (at >= 2 && code.substr(at - 2, 2) == "vk") {
            start = at - 2;
        } else if (at >= 1 && code[at - 1] == 'm') {
            start = at - 1;
        } else {
            continue;
        }

        if (start > 0 && isWordChar(code[start - 1])) {
            continue;
        }

        std::size_t end = at + std::string_view("Destroy").size();
        while (end < code.size() && std::isalpha(static_cast<std::uint8_t>(code[end]))) {
            ++end;
        }

        const std::size_t paren = skipSpace(code, end);
        if (paren < code.size() && code[paren] == '(') {
            return std::string(code.substr(start, end - start));
        }
    }

    return std::nullopt;
}

const std::array sLineRules{
    /// **Every Vulkan handle the backend owns is held by `RtxVulkan::Owned`.** `handled.hpp` is the one place
    /// `vkDestroyX(device, handle, allocator)` is spelled; a class that spells it itself pays a destructor,
    /// a null check and a `const Device&` member. A loaded destroyer (`mDestroyX`) is matched too. The
    /// surface takes the instance, which `Owned` has no parent of, and ends through a loaded entry point.
    LineRule{ .mName = "everyDeviceParentedVulkanHandleIsHeldByOwned",
        .mPlaces = { sBackend },
        .mMatch = destroyCallOn,
        .mExample = "vkDestroyBuffer(device, buffer, nullptr);",
        .mAllowedFiles = { "handled.hpp" },
        .mAllowedNames = { "mDestroySurface" },
        .mFix = "hold it as Owned<Handle, vkDestroyX> and delete the destructor" },
    /// **A handle ended at once is held by `RtxVulkan::Immediate` only where the graveyard cannot outlive it.**
    /// Everything else is `Owned`, which buries, so a handle a submit may still read is never ended under
    /// it. The three outside it say why where they are declared: the clock's semaphore and the pipeline
    /// cache, which the device takes apart after its graveyard, and the swapchain.
    LineRule{ .mName = "onlyWhatOutlivesTheGraveyardIsEndedAtOnce",
        .mPlaces = { sBackend },
        .mMatch = [](std::string_view code) { return spelled(code, "Immediate<"); },
        .mExample = "Immediate<VkFence, vkDestroyFence> mFence;",
        .mAllowedFiles = { "timeline.hpp", "timeline.cpp", "pipelinecache.hpp", "pipelinecache.cpp", "swapchain.hpp",
            "swapchain.cpp" },
        .mFix = "hold it as Owned, which buries it" },
    /// **A call on the device says a lost device as one**: `checkVk` takes the device wherever one stands,
    /// so `VK_ERROR_DEVICE_LOST` from any call ends as a crash with the fault, and the form without one is
    /// for the instance, a physical device, the surface, and the device's own making.
    LineRule{ .mName = "onlyTheInstanceAndPhysicalDeviceCheckWithoutADevice",
        .mPlaces = { sBackend },
        .mMatch = [](std::string_view code) { return spelled(code, "checkVkWithoutDevice("); },
        .mExample = "checkVkWithoutDevice(vkQueueWaitIdle(queue), \"wait\");",
        .mAllowedFiles = { "result.hpp", "result.cpp", "handled.hpp", "instance.cpp", "physicaldevice.cpp",
            "logicaldevice.cpp", "surface.cpp", "zonecounters.cpp" },
        .mFix = "hand `checkVk` the device, whose loss it would otherwise throw rather than report" },
    /// **A scene slot a renderer hands out is held by `Rtx::ViewScene`**, which gives it back. A take in a
    /// constructor and a drop in a destructor are two classes and a throw apart: a constructor that unwinds
    /// after the take leaks the slot for the renderer's life, and a drop of a slot already dropped puts it
    /// on the free list twice. The renderers that hand slots out, and the handle, spell the pair.
    LineRule{ .mName = "everyViewSceneIsHeldByViewScene",
        .mPlaces
        = { sCore, sBackend, sourceRoot() / "apps" / "openmw" / "mwrender" / "rtx", sourceRoot() / "apps" / "rtxtool" },
        .mMatch =
            [](std::string_view code) {
                const std::optional<std::string> take = spelled(code, "addViewScene(");
                return take.has_value() ? take : spelled(code, "dropViewScene(");
            },
        .mExample = "const SceneSlot scene = renderer.addViewScene();",
        .mAllowedFiles = { "viewscene.cpp", "sceneholder.hpp", "vulkanrenderer.hpp", "vulkanrenderer.cpp",
            "nullrenderer.hpp", "nullrenderer.cpp" },
        .mFix = "hold an Rtx::ViewScene and delete the drop" },
};

struct RtxSourceRulesTest : SourceTreeFixture {
    static void SetUpTestSuite() {
        SourceTreeFixture::SetUpTestSuite();
        sIncludes = std::make_unique<IncludeGraph>(*sTree);
    }

    static void TearDownTestSuite() {
        sIncludes.reset();
        SourceTreeFixture::TearDownTestSuite();
    }

    static inline std::unique_ptr<IncludeGraph> sIncludes;
};

struct RtxLineRuleTest : SourceTreeFixture, ::testing::WithParamInterface<LineRule> {};

TEST_P(RtxLineRuleTest, holdsAndEveryAllowanceIsMet) {
    expectHolds(GetParam());
}

INSTANTIATE_TEST_SUITE_P(RtxSourceRules, RtxLineRuleTest, ::testing::ValuesIn(sLineRules), nameOfRule);

/// No program links the Vulkan loader: volk loads it where an instance is made
/// (`openmw-rtx-vulkan-api`).
///
/// **A program that imports the loader does not start without it**, nor says why it cannot
/// draw, and on Windows one that imports a function an old loader lacks stops in a
/// dialog before `main`. `VK_NO_PROTOTYPES` keeps every call that bypasses volk from
/// compiling, so a link of the import library is the one way back, and this finds it.
TEST_F(RtxSourceRulesTest, noProgramLinksTheVulkanLoader) {
    std::vector<std::string> found;
    bool namesTheApi = false;
    const auto scan = [&](const std::filesystem::path& file) {
        const std::vector<std::string>& lines = sTree->linesOf(file);
        for (std::size_t at = 0; at < lines.size(); ++at) {
            const std::string_view code = std::string_view(lines[at]).substr(0, lines[at].find('#'));
            if (code.find("Vulkan::Vulkan") != std::string_view::npos) {
                found.push_back(
                    genericName(file.lexically_relative(sourceRoot())) + ':' + std::to_string(at + 1) + ": " + lines[at]
                );
            }
            namesTheApi = namesTheApi || code.find("openmw-rtx-vulkan-api") != std::string_view::npos;
        }
    };

    scan(sourceRoot() / "CMakeLists.txt");
    for (const char* const place : { "apps", "cmake", "components", "extern" }) {
        for (const std::filesystem::path& file : sTree->filesUnder(sourceRoot() / place)) {
            if (file.filename() == "CMakeLists.txt" || file.extension() == ".cmake") {
                scan(file);
            }
        }
    }

    EXPECT_TRUE(namesTheApi) << "no CMake file read names the target a program links instead";
    EXPECT_TRUE(found.empty()) << "a target links the Vulkan loader; link `openmw-rtx-vulkan-api`:\n" << joined(found);
}

/// No compute shader traces a ray but the trace's stages.
///
/// **A ray query inside a compute dispatch answered differently from run to run** — a candidate
/// counted twice or not at all — while another process shared the card, and never inside a
/// ray-tracing launch. So this asks of every `.comp` and what it includes whether it reaches
/// `rayQueryEXT`. **The trace's stages are dispatches all the same** (`docs/light.md`,
/// "The shaders" and "Every stage is a compute dispatch"): what that costs in repeatability is
/// measured with `./omw repeat` and not ruled out here. Each of them reaches the traversal, the paint's by the
/// resolve it shares, which starts no query.
TEST_F(RtxSourceRulesTest, noComputeShaderTracesARay) {
    const std::filesystem::path shaders = sBackend / "shaders";
    const std::set<std::string, std::less<>> stages{ "fogdepth.comp", "fogscatter.comp", "visibility.comp",
        "paint.comp", "direct.comp", "media.comp", "panes.comp", "bounce.comp", "landing.comp", "unbounced.comp" };

    std::vector<std::string> found;
    std::set<std::string, std::less<>> traced;
    for (const std::filesystem::path& file : sTree->filesUnder(shaders)) {
        if (file.extension() != ".comp") {
            continue;
        }

        for (const std::filesystem::path& reached : sIncludes->reachedBy(file)) {
            const std::vector<std::string>& lines = sTree->linesOf(reached);
            const bool queries = std::ranges::any_of(lines, [](const std::string& line) {
                return line.find("rayQueryEXT") != std::string::npos;
            });
            if (!queries) {
                continue;
            }
            const std::string name = Files::pathToUnicodeString(file.filename());
            if (stages.contains(name)) {
                traced.insert(name);
            } else {
                found.push_back(name + " reaches " + genericName(reached.lexically_relative(shaders)));
            }
        }
    }

    EXPECT_TRUE(found.empty()) << "a compute shader traces a ray, which answers differently under another "
                                  "process's preemption — make the pass a launch:\n"
                               << joined(found);
    for (const std::string& stage : stages) {
        EXPECT_TRUE(traced.contains(stage)) << stage << " is a trace's stage and traces no ray: drop it";
    }
}

/// **Every store of an image goes through the census** (`census.glsl`): `RTX_STORE_COUNTED` for
/// a float, which counts it, and `RTX_STORE_WORDS` for words, whose packing counted the
/// floats it took. A raw `imageStore` is a store a NaN crosses uncounted. The probes are the
/// tests' instruments, which store what a test hands them and run in no frame.
TEST_F(RtxSourceRulesTest, everyImageStoreGoesThroughTheCensus) {
    const std::filesystem::path shaders = sBackend / "shaders";
    const std::filesystem::path census = (shaders / "lib" / "census.glsl").lexically_normal();
    const std::filesystem::path probes = (shaders / "probes").lexically_normal();

    std::vector<std::string> found;
    bool censusStores = false;
    for (const std::filesystem::path& file : sTree->filesUnder(shaders)) {
        const std::vector<std::string>& lines = sTree->linesOf(file);
        for (std::size_t at = 0; at < lines.size(); ++at) {
            if (lines[at].find("imageStore(") == std::string::npos) {
                continue;
            }
            if (file == census) {
                censusStores = true;
            } else if (file.parent_path() != probes) {
                found.push_back(genericName(file.lexically_relative(shaders)) + ":" + std::to_string(at + 1));
            }
        }
    }

    EXPECT_TRUE(censusStores) << "the census stores nothing itself, so this matches nothing";
    EXPECT_TRUE(found.empty()) << "a store no census counts — use RTX_STORE_COUNTED or RTX_STORE_WORDS:\n"
                               << joined(found);
}

/// **Every temporal filter weighs its taps by the one gather** (`RTX_HISTORY_MATCH` and
/// `RTX_HISTORY_GATHER` in `surfacematch.glsl`): a kernel that calls `historyShare` itself has written
/// the gather again, and the five copies the reviews found had drifted apart — one lost its "no history"
/// test. A kernel still reads its own payload at each tap, in the statements it hands the gather.
TEST_F(RtxSourceRulesTest, everyHistoryIsWeighedByTheOneGather) {
    const std::filesystem::path shaders = sBackend / "shaders";
    const std::filesystem::path library = (shaders / "lib" / "surfacematch.glsl").lexically_normal();

    std::vector<std::string> found;
    bool gathered = false;
    for (const std::filesystem::path& file : sTree->filesUnder(shaders)) {
        const std::vector<std::string>& lines = sTree->linesOf(file);
        for (std::size_t at = 0; at < lines.size(); ++at) {
            if (lines[at].find("historyShare(") == std::string::npos) {
                continue;
            }
            if (file == library) {
                gathered = true;
            } else {
                found.push_back(genericName(file.lexically_relative(shaders)) + ":" + std::to_string(at + 1));
            }
        }
    }

    EXPECT_TRUE(gathered) << "the gather calls no `historyShare`, so this matches nothing";
    EXPECT_TRUE(found.empty()) << "a history weighed outside RTX_HISTORY_GATHER:\n" << joined(found);
}

/// **The census has a word for every module the build compiles**, the probes among them,
/// since the tests' device counts: one past `CENSUS_KERNELS` stops the device as its first
/// pipeline is made, which a run that never makes it would not see.
TEST_F(RtxSourceRulesTest, theCensusHasAWordForEveryModule) {
    constexpr std::array<std::string_view, 7> stages{ ".comp", ".rgen", ".rchit", ".rahit", ".rmiss", ".vert",
        ".frag" };

    std::uint32_t modules = 0;
    for (const std::filesystem::path& file : sTree->filesUnder(sBackend / "shaders")) {
        if (std::ranges::find(stages, genericName(file.extension())) != stages.end()) {
            ++modules;
        }
    }

    EXPECT_GT(modules, 0u);
    EXPECT_LE(modules, RtxVulkan::Shaders::CENSUS_KERNELS);
}

/// **A header both languages read stands with the C++ that reads it.** The core's shader
/// folder holds what core C++ reads, and a header that only the backend and its GLSL read is
/// the backend's, in `components/rtxvulkan/shaders/shared/`, whatever it states: the GLSL
/// that uses it lives in the backend already. And nothing of the core reads the backend.
TEST_F(RtxSourceRulesTest, aSharedHeaderStandsWithTheCodeThatReadsIt) {
    const std::filesystem::path shaders = sCore / "shaders";

    std::set<std::string, std::less<>> read;
    std::vector<std::string> found;
    for (const std::filesystem::path& file : sTree->filesUnder(sCore)) {
        const std::filesystem::path extension = file.extension();
        if (extension != ".cpp" && extension != ".hpp" && extension != ".h") {
            continue;
        }

        for (const std::string& line : sTree->linesOf(file)) {
            const std::optional<Included> included = includedBy(line);
            if (!included.has_value()) {
                continue;
            }

            if (included->mPath.starts_with("components/rtxvulkan/")) {
                found.push_back(
                    genericName(file.lexically_relative(sourceRoot())) + ": <" + included->mPath + "> is the backend's"
                );
            }

            const std::filesystem::path named = included->mQuoted
                ? (file.parent_path() / included->mPath).lexically_normal()
                : (sourceRoot() / included->mPath).lexically_normal();
            if (named.parent_path() == shaders && named != file) {
                read.insert(Files::pathToUnicodeString(named.filename()));
            }
        }
    }

    EXPECT_FALSE(read.empty()) << "no file of the core reads a shared header, so this matches nothing";
    for (const std::filesystem::path& file : sTree->filesUnder(shaders)) {
        const std::string name = Files::pathToUnicodeString(file.filename());
        if (file.extension() == ".h" && file.parent_path() == shaders && !read.contains(name)) {
            found.push_back(
                "components/rtx/shaders/" + name
                + ": no file of the core reads it — it belongs in components/rtxvulkan/shaders/shared/"
            );
        }
    }

    EXPECT_TRUE(found.empty()) << joined(found);
}

/// The files `rtx/tests.cmake` names for `name`, a target its `target_sources` calls add to or a
/// list its `set` makes, as paths: every call's, without the keywords and the variables a call
/// names.
std::vector<std::filesystem::path> listedIn(SourceTree& tree, const std::string_view name) {
    const std::string named = std::string(name);
    const std::set<std::string, std::less<>> keywords
        = { "PRIVATE", "PUBLIC", "INTERFACE", "FILE_SET", "HEADERS", "BASE_DIRS", "FILES" };

    // Whether `text` starts with the name, taking it off if so.
    const auto takesName = [&](std::string_view& text) {
        if (!text.starts_with(named)) {
            return false;
        }
        const std::string_view after = text.substr(named.size());
        if (!after.empty() && after.front() != ' ' && after.front() != ')') {
            return false;
        }
        text = after;
        return true;
    };

    std::vector<std::filesystem::path> files;
    bool inside = false;
    // gersemi wraps a long call with its first argument on the line after the bare command.
    bool wrapped = false;
    for (const std::string& line : tree.linesOf(sTests / "rtx" / "tests.cmake")) {
        std::string_view rest = std::string_view(line).substr(skipSpace(line, 0));
        if (!inside) {
            bool opens = false;
            if (wrapped) {
                opens = takesName(rest);
            }
            wrapped = false;
            for (const std::string_view command : { "set(", "target_sources(" }) {
                if (rest == command) {
                    wrapped = true;
                } else if (rest.starts_with(command)) {
                    std::string_view after = rest.substr(command.size());
                    if (takesName(after)) {
                        opens = true;
                        rest = after;
                    }
                }
            }
            if (!opens) {
                continue;
            }
            inside = true;
        }

        const std::size_t close = rest.find(')');
        std::istringstream words{ std::string(rest.substr(0, close)) };
        for (std::string word; words >> word;) {
            if (!keywords.contains(word) && !word.starts_with('$') && !word.starts_with('"')) {
                files.push_back((sTests / word).lexically_normal());
            }
        }
        if (close != std::string_view::npos) {
            inside = false;
        }
    }

    return files;
}

/// **A test lives in the binary its needs decide.** A file of `rtx-gpu-tests` reaches the
/// device's support and holds only tests over its fixtures, and a file of `components-tests`
/// reaches none of it: CI runs the one and not the other, because hosted runners have no
/// GPU, so a plain `TEST` among the device's files is a test CI never runs.
TEST_F(RtxSourceRulesTest, everyTestIsInTheBinaryItsNeedsDecide) {
    const auto reachesDevice = [](const std::filesystem::path& file) {
        return std::ranges::any_of(sIncludes->reachedBy(file), [](const std::filesystem::path& one) {
            return genericName(one).find("/rtxvulkan/support/device/") != std::string::npos;
        });
    };

    // What `rtx-gpu-tests` lists beside its tests: the shared `main`, and the support of both binaries
    // and of the device.
    const auto isSupport = [](const std::filesystem::path& file) {
        const std::string name = genericName(file);
        return file.filename() == "main.cpp" || name.find("/rtx/support/") != std::string::npos
            || name.find("/rtxvulkan/support/") != std::string::npos;
    };

    std::vector<std::string> found;
    const std::vector<std::filesystem::path> device = listedIn(*sTree, "rtx-gpu-tests");
    ASSERT_FALSE(device.empty()) << "tests.cmake lists no files of rtx-gpu-tests: the target was renamed";
    for (const std::filesystem::path& file : device) {
        if (file.extension() != ".cpp" || isSupport(file)) {
            continue;
        }
        if (!reachesDevice(file)) {
            found.push_back(
                Files::pathToUnicodeString(file.filename()) + " opens no device: list it in components-tests"
            );
        }

        const std::vector<std::string>& lines = sTree->linesOf(file);
        for (std::size_t at = 0; at < lines.size(); ++at) {
            const std::string_view code = codeOf(lines[at]).substr(skipSpace(lines[at], 0));
            if (code.starts_with("TEST(") || code.starts_with("TEST_P(")) {
                found.push_back(
                    Files::pathToUnicodeString(file.filename()) + ':' + std::to_string(at + 1)
                    + ": a test over no device fixture, which CI never runs here"
                );
            }
        }
    }

    const std::vector<std::filesystem::path> host = listedIn(*sTree, "components-tests");
    ASSERT_FALSE(host.empty()) << "tests.cmake lists no files of components-tests: the target was renamed";
    for (const std::string_view list : { "components-tests", "openmw-rtx-test-support" }) {
        for (const std::filesystem::path& file : listedIn(*sTree, list)) {
            if (reachesDevice(file)) {
                found.push_back(
                    Files::pathToUnicodeString(file.filename())
                    + " reaches the device's support: list it in rtx-gpu-tests"
                );
            }
        }
    }

    EXPECT_TRUE(found.empty()) << joined(found);
}
} // namespace
} // namespace TestingOpenMW
