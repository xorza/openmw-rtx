#include <algorithm>
#include <array>
#include <cstddef>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include "sourcetree.hpp"

/// The rules that hold for every part of the fork's code.
namespace TestingOpenMW {
namespace {
const std::filesystem::path sTests = sourceRoot() / "apps" / "components_tests";
const std::filesystem::path sComponents = sourceRoot() / "components";
const std::filesystem::path sGameSide = sourceRoot() / "apps" / "openmw" / "mwrender" / "rtx";
const std::filesystem::path sHarness = sourceRoot() / "apps" / "rtxtool";

/// A preprocessor conditional on `code`, `#if`, `#ifdef`, `#ifndef` or `#elif`, as its directive.
std::optional<std::string> conditionalOn(const std::string_view code) {
    const std::size_t hash = skipSpace(code, 0);
    if (hash >= code.size() || code[hash] != '#') {
        return std::nullopt;
    }
    const std::size_t word = skipSpace(code, hash + 1);
    std::size_t end = word;
    while (end < code.size() && isWordChar(code[end])) {
        ++end;
    }
    const std::string_view directive = code.substr(word, end - word);
    if (directive == "if" || directive == "ifdef" || directive == "ifndef" || directive == "elif") {
        return "#" + std::string(directive);
    }
    return std::nullopt;
}

/// What names a GPU's vendor or driver on `code`: the vendor's number Vulkan reports, a driver's
/// identity, or the two vendors' PCI numbers.
std::optional<std::string> vendorOn(const std::string_view code) {
    for (const std::string_view name : { "vendorID", "VK_DRIVER_ID_", "0x10de", "0x10DE", "0x1002" }) {
        if (code.find(name) != std::string_view::npos) {
            return std::string(name);
        }
    }
    return std::nullopt;
}

const std::array sLineRules{
    /// **A death the fork's tests assert goes through `TestingOpenMW::expectDies`**, whose child keeps no core: a
    /// bare one writes a core to the journal on every run.
    LineRule{ .mName = "everyDeathIsAssertedWithoutACore",
        .mPlaces = { sTests / "rtx", sTests / "rtxvulkan", sTests / "myguirtx", sTests / "rtxtool",
            sourceRoot() / "apps" / "openmw_tests" / "mwrender", sourceRoot() / "components" / "testing" },
        .mMatch =
            [](std::string_view code) {
                const std::optional<std::string> death = spelled(code, "_DEATH(");
                return death.has_value() ? death : spelled(code, "_EXIT(");
            },
        .mExample = "EXPECT_DEATH(run(), \"\");",
        .mAllowedFiles = { "death.hpp" },
        .mFix = "assert it with TestingOpenMW::expectDies, which keeps its core out of the journal" },
    /// **The preprocessor switches only where nothing else can** (`AGENTS.md`, Conventions): a build flag is
    /// read once into a `constexpr bool`, and code only one build or system has is a file CMake chooses.
    LineRule{ .mName = "noFileOfTheForkSwitchesOnThePreprocessor",
        .mPlaces = forkFolders(),
        .mMatch = conditionalOn,
        .mExample = "#ifdef _WIN32",
        .mFix = "read the flag once into a constexpr bool, or let CMake choose a file" },
    /// **GPU vendors stand behind one entity** (`AGENTS.md`, Conventions): the driver's identity is read
    /// once, at device creation (`physicaldevice.cpp`), into the profile that answers for it
    /// (`driverprofile.cpp`). The pipeline cache's header names the device it was made on, which Vulkan's
    /// own header spells by vendor, and asks nothing of the vendor.
    LineRule{ .mName = "noFileOfTheForkAsksTheVendor",
        .mPlaces = forkFolders(),
        .mMatch = vendorOn,
        .mExample = "if (properties.vendorID == 0x10de)",
        .mAllowedFiles = { "driverprofile.cpp", "physicaldevice.cpp", "pipelinecache.cpp" },
        .mFix = "ask a capability of the driver's profile, chosen once at device creation" },
};

struct SourceTreeTest : SourceTreeFixture {};

struct LineRuleTest : SourceTreeFixture, ::testing::WithParamInterface<LineRule> {};

TEST_P(LineRuleTest, holdsAndEveryAllowanceIsMet) {
    expectHolds(GetParam());
}

INSTANTIATE_TEST_SUITE_P(SourceTree, LineRuleTest, ::testing::ValuesIn(sLineRules), nameOfRule);

/// **Every header of the fork's includes itself once**, by `#pragma once` (`AGENTS.md`, Conventions). The
/// headers GLSL reads as well are `.h`, which `portable.h` says why are guarded otherwise.
TEST_F(SourceTreeTest, everyHeaderOfTheForkIsPragmaOnce) {
    std::vector<std::string> found;
    std::size_t headers = 0;
    for (const std::filesystem::path& place : forkFolders()) {
        for (const std::filesystem::path& file : sTree->filesUnder(place)) {
            if (file.extension() != ".hpp") {
                continue;
            }
            ++headers;
            const std::vector<std::string>& lines = sTree->linesOf(file);
            if (std::ranges::find(lines, "#pragma once") == lines.end()) {
                found.push_back(genericName(file.lexically_relative(sourceRoot())));
            }
        }
    }

    EXPECT_GT(headers, 0u) << "no header read";
    EXPECT_TRUE(found.empty()) << "a header with no `#pragma once`:\n" << joined(found);
}

/// The library a file or header at `path`, from the tree's root, is of: the one of the innermost folder
/// around it. Null in no library's.
const Library* libraryOf(const std::vector<Library>& libraries, const std::string_view path) {
    const Library* innermost = nullptr;
    for (const Library& library : libraries) {
        if (path.starts_with(library.mFolder + '/')
            && (innermost == nullptr || library.mFolder.size() > innermost->mFolder.size())) {
            innermost = &library;
        }
    }
    return innermost;
}

bool isCpp(const std::filesystem::path& file) {
    // The headers GLSL reads as well are `.h`, and include across folders as any header does.
    return file.extension() == ".cpp" || file.extension() == ".hpp" || file.extension() == ".h";
}

/// **A library includes only from the libraries it names, and names only those it includes from**, so what a
/// file may reach is read off the one list of its folder, and the list says what is so. As `gn check` holds a
/// target to its `deps`; the linker holds none of it (`cmake/Libraries.cmake`).
TEST_F(SourceTreeTest, aLibraryIncludesFromWhatItNamesAndNothingElse) {
    const std::vector<Library> libraries = readLibraries();
    ASSERT_FALSE(libraries.empty()) << "the build wrote no `libraries.txt`";

    std::vector<std::string> found;
    std::map<const Library*, std::set<std::string, std::less<>>> used;
    for (const std::filesystem::path& root :
        { sComponents / "rtx", sComponents / "rtxvulkan", sourceRoot() / "components" / "myguirtx", sComponents / "nav",
            sComponents / "sky", sComponents / "dlss", sourceRoot() / "apps" / "openmw", sHarness }) {
        for (const std::filesystem::path& file : sTree->filesUnder(root)) {
            const std::string relative = genericName(file.lexically_relative(sourceRoot()));
            // The game's `main` is of its program, which ties the libraries, and not of the library beside it.
            if (!isCpp(file) || relative == "apps/openmw/main.cpp") {
                continue;
            }
            const Library* const from = libraryOf(libraries, relative);
            if (from == nullptr) {
                found.push_back(relative + ": its folder is no library's");
                continue;
            }

            for (const std::string& line : sTree->linesOf(file)) {
                const std::optional<Included> included = includedBy(line);
                if (!included.has_value() || included->mQuoted) {
                    continue;
                }
                const Library* const to = libraryOf(libraries, included->mPath);
                if (to == nullptr || to == from) {
                    continue;
                }
                used[from].insert(to->mTarget);
                if (std::ranges::find(from->mDepends, to->mTarget) == from->mDepends.end()) {
                    found.push_back(
                        std::format(
                            "{}: <{}> is of {}, which {} does not depend on", relative, included->mPath, to->mTarget,
                            from->mTarget
                        )
                    );
                }
            }
        }
    }

    for (const Library& library : libraries) {
        for (const std::string& named : library.mDepends) {
            if (std::ranges::find(libraries, named, &Library::mTarget) != libraries.end()
                && !used[&library].contains(named)) {
                found.push_back(library.mTarget + ": depends on " + named + ", which it includes nothing from");
            }
        }
    }

    EXPECT_TRUE(found.empty()) << joined(found);
}

/// **A quoted include names a header of the file's own folder and any other is spelled from the root**, so
/// the direction is read off every line that crosses a folder. And nothing under `components/` includes a
/// program's header.
TEST_F(SourceTreeTest, anIncludeIsQuotedInItsOwnFolderAndSpelledFromTheRootOutsideIt) {
    std::vector<std::string> found;
    std::size_t includes = 0;
    for (const std::filesystem::path& root : forkFolders()) {
        for (const std::filesystem::path& file : sTree->filesUnder(root)) {
            if (!isCpp(file)) {
                continue;
            }
            const std::string relative = genericName(file.lexically_relative(sourceRoot()));
            const std::string folder = genericName(file.parent_path().lexically_relative(sourceRoot()));
            for (const std::string& line : sTree->linesOf(file)) {
                const std::optional<Included> included = includedBy(line);
                if (!included.has_value()) {
                    continue;
                }
                ++includes;

                if (included->mQuoted) {
                    if (included->mPath.find('/') != std::string::npos
                        || !std::filesystem::exists(file.parent_path() / included->mPath)) {
                        found.push_back(
                            relative + ": \"" + included->mPath + "\" is not in its own folder — spell it from the root"
                        );
                    }
                } else if (relative.starts_with("components/") && included->mPath.starts_with("apps/")) {
                    found.push_back(relative + ": <" + included->mPath + "> is the game's or a program's");
                } else if (genericName(std::filesystem::path(included->mPath).parent_path()) == folder) {
                    found.push_back(
                        relative + ": <" + included->mPath + "> is in its own folder — quote it among the folder's own"
                    );
                }
            }
        }
    }

    EXPECT_GT(includes, 0u);
    EXPECT_TRUE(found.empty()) << joined(found);
}

/// **Every file of the fork's libraries is named in its folder's CMake file**: an entry shader left out
/// of `RTX_SHADERS` is never built and fails only when a pass asks for it, and a header left out of its
/// layer's file set is one no IDE lists and no install carries. A folder with no CMake file of its own is the
/// nearest one's above it, and a file is named from there, which is how every list spells it; the CMake file,
/// the linter's and a document are files of no list.
TEST_F(SourceTreeTest, everyFileIsNamedInItsFoldersCMakeFile) {
    std::map<std::filesystem::path, std::set<std::string, std::less<>>> lists;
    const auto namedIn = [&](const std::filesystem::path& list) -> const std::set<std::string, std::less<>>& {
        const auto [at, added] = lists.try_emplace(list);
        if (added) {
            for (const std::string& line : sTree->linesOf(list)) {
                constexpr std::string_view between = " \t()\"";
                for (std::size_t from = line.find_first_not_of(between); from != std::string::npos;) {
                    const std::size_t end = line.find_first_of(between, from);
                    at->second.insert(line.substr(from, end == std::string::npos ? end : end - from));
                    from = end == std::string::npos ? end : line.find_first_not_of(between, end);
                }
            }
        }
        return at->second;
    };

    std::vector<std::string> found;
    for (const std::filesystem::path& root :
        { sComponents / "rtx", sComponents / "rtxvulkan", sourceRoot() / "components" / "myguirtx", sComponents / "nav",
            sComponents / "sky", sComponents / "dlss", sGameSide, sHarness }) {
        ASSERT_TRUE(std::filesystem::exists(root / "CMakeLists.txt")) << root;
        for (const std::filesystem::path& file : sTree->filesUnder(root)) {
            const std::string name = genericName(file.filename());
            if (name == "CMakeLists.txt" || name == ".clang-tidy" || file.extension() == ".md") {
                continue;
            }
            std::filesystem::path folder = file.parent_path();
            while (!std::filesystem::exists(folder / "CMakeLists.txt")) {
                folder = folder.parent_path();
            }
            const std::string relative = genericName(file.lexically_relative(folder));
            if (!namedIn(folder / "CMakeLists.txt").contains(relative)) {
                found.push_back(
                    std::format(
                        "{} is named in no list of {}", relative,
                        genericName((folder / "CMakeLists.txt").lexically_relative(sourceRoot()))
                    )
                );
            }
        }
    }

    EXPECT_TRUE(found.empty()) << joined(found);
}
} // namespace
} // namespace TestingOpenMW
