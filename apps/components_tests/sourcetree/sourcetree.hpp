#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <initializer_list>
#include <iosfwd>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

/// What the tree says about itself, asked of the sources rather than of a build, so a rule holds on every run and not
/// only when somebody remembers to check it. This reads the tree and knows no part of it: each part's rules stand with
/// its tests.
namespace TestingOpenMW {
/// The tree's root, the build's own.
const std::filesystem::path& sourceRoot();

/// Whether `path`, from the tree's root, is of a folder of the fork's that is part of `openmw-components`, whose other
/// folders are upstream's.
bool isPartOfComponents(std::string_view path);

/// **Every folder of the fork's own C++**, none inside another: the library graph's but the game's, and what stands
/// inside `openmw-components` or beside the graph. A folder that holds libraries is named whole, so that one of its
/// own that is no library's is read too. Upstream's code is not brought in line with the fork's conventions.
std::vector<std::filesystem::path> forkFolders();

/// `path` with forward slashes and as UTF-8, as a tree path is written in a list.
std::string genericName(const std::filesystem::path& path);

bool isWordChar(char c);

/// The first place in `text` from `at` on that is no space.
std::size_t skipSpace(std::string_view text, std::size_t at);

/// `line` without its comment.
std::string_view codeOf(std::string_view line);

/// What an `#include` line names, and whether between quotes or angle brackets.
struct Included {
    std::string mPath;
    bool mQuoted = false;
};

/// What an `#include` line names, or nothing for any other line.
std::optional<Included> includedBy(std::string_view line);

/// What an `#include` line names, where that begins with one of `beginnings`.
std::optional<std::string> includeOfAny(std::string_view code, std::initializer_list<std::string_view> beginnings);

/// `name` on `code` as the thing matched, or nothing.
std::optional<std::string> spelled(std::string_view code, std::string_view name);

std::string joined(const std::vector<std::string>& lines);

/// **The tree as the rules read it, each file read once for the suite**: the rules walk the same folders, and a walk a
/// rule read the tree with cost some ten thousand opens a run.
class SourceTree {
public:
    /// Every line of `file`, read the first time it is asked for.
    const std::vector<std::string>& linesOf(const std::filesystem::path& file);

    /// Every regular file anywhere under `place`, in path order, listed the first time it is asked for.
    const std::vector<std::filesystem::path>& filesUnder(const std::filesystem::path& place);

private:
    std::map<std::filesystem::path, std::vector<std::string>> mLines;
    std::map<std::filesystem::path, std::vector<std::filesystem::path>> mListings;
};

/// **A rule a line of the tree may break**, one row of a part's table: where it is looked for, what breaks
/// it, and where it stands broken on purpose. **Every allowance is met**, or it is a dead entry that
/// would let a later break through unseen, and **the match is shown to match** a line written for it,
/// so a rule that finds nothing has shown it could have.
struct LineRule {
    std::string_view mName;
    std::vector<std::filesystem::path> mPlaces;

    /// The thing broken on `code`, comments stripped, or nothing.
    std::optional<std::string> (*mMatch)(std::string_view code);

    /// A line `mMatch` must find a break on.
    std::string_view mExample;

    /// Files the rule does not hold in, by name, each of which breaks it, for a reason given where the
    /// row stands.
    std::set<std::string, std::less<>> mAllowedFiles{};

    /// Things matched that the rule allows anywhere, each of which is met.
    std::set<std::string, std::less<>> mAllowedNames{};

    /// What a break says to do.
    std::string_view mFix;

    /// The extensions the rule reads.
    std::set<std::string, std::less<>> mExtensions{ ".cpp", ".hpp" };
};

void PrintTo(const LineRule& rule, std::ostream* out);

/// A rule's name, which its test is told apart by.
std::string nameOfRule(const ::testing::TestParamInfo<LineRule>& info);

/// A library of the graph: its target, its folder from the tree's root, or nothing where nothing holds its includes,
/// and the targets it depends on.
struct Library {
    std::string mTarget;
    std::string mFolder;
    std::vector<std::string> mDepends;
};

/// The graph as CMake wrote it (`cmake/Libraries.cmake`), a line a library: its target, its folder, its
/// archive, and what it depends on.
std::vector<Library> readLibraries();

/// The tests that read the tree, which a suite of them shares.
struct SourceTreeFixture : ::testing::Test {
    static void SetUpTestSuite() { sTree = std::make_unique<SourceTree>(); }

    static void TearDownTestSuite() { sTree.reset(); }

    /// Fails the test unless `rule` holds, finds its own example, and meets each of its allowances.
    static void expectHolds(const LineRule& rule);

    static inline std::unique_ptr<SourceTree> sTree;
};
} // namespace TestingOpenMW
