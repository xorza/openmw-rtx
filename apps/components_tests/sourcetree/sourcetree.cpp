#include "sourcetree.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <ostream>
#include <sstream>

#include <components/files/conversion.hpp>

namespace TestingOpenMW {
const std::filesystem::path& sourceRoot() {
    static const std::filesystem::path sRoot{ OPENMW_PROJECT_SOURCE_DIR };
    return sRoot;
}

namespace {
constexpr std::array<std::string_view, 4> sPartsOfComponents{ "components/contentstore", "components/crashcatcher",
    "components/graphite", "components/platform" };

bool isUnder(const std::string_view path, const std::string_view folder) {
    return path.size() > folder.size() && path.starts_with(folder) && path[folder.size()] == '/';
}
} // namespace

bool isPartOfComponents(const std::string_view path) {
    return std::ranges::any_of(sPartsOfComponents, [&](const std::string_view part) { return isUnder(path, part); });
}

std::vector<std::filesystem::path> forkFolders() {
    constexpr std::string_view game = "apps/openmw";
    std::set<std::string, std::less<>> folders{ "apps/rtxbuild" };
    folders.insert(sPartsOfComponents.begin(), sPartsOfComponents.end());
    for (const Library& library : readLibraries()) {
        if (library.mFolder.empty() || library.mFolder == game) {
            continue;
        }
        // `components/rtx` for `components/rtx/scene`, but the game's folders are upstream's around the fork's.
        const std::size_t whole = library.mFolder.find('/', library.mFolder.find('/') + 1);
        folders.insert(isUnder(library.mFolder, game) ? library.mFolder : library.mFolder.substr(0, whole));
    }

    std::vector<std::filesystem::path> outermost;
    for (const std::string& folder : folders) {
        if (std::ranges::none_of(folders, [&](const std::string& other) { return isUnder(folder, other); })) {
            outermost.push_back(sourceRoot() / folder);
        }
    }
    return outermost;
}

std::string genericName(const std::filesystem::path& path) {
    const std::u8string spelled = path.generic_u8string();
    return std::string(spelled.begin(), spelled.end());
}

bool isWordChar(const char c) {
    return std::isalnum(static_cast<std::uint8_t>(c)) || c == '_';
}

std::size_t skipSpace(const std::string_view text, std::size_t at) {
    while (at < text.size() && std::isspace(static_cast<std::uint8_t>(text[at]))) {
        ++at;
    }
    return at;
}

std::string_view codeOf(const std::string_view line) {
    return line.substr(0, line.find("//"));
}

std::optional<Included> includedBy(const std::string_view line) {
    if (!line.starts_with("#include")) {
        return std::nullopt;
    }

    const std::size_t open = line.find_first_of("\"<");
    if (open == std::string_view::npos) {
        return std::nullopt;
    }

    const bool quoted = line[open] == '"';
    const std::size_t close = line.find(quoted ? '"' : '>', open + 1);
    if (close == std::string_view::npos) {
        return std::nullopt;
    }

    return Included{ .mPath = std::string(line.substr(open + 1, close - open - 1)), .mQuoted = quoted };
}

std::optional<std::string> includeOfAny(
    const std::string_view code,
    const std::initializer_list<std::string_view> beginnings
) {
    const std::optional<Included> included = includedBy(code);
    if (!included.has_value() || included->mQuoted) {
        return std::nullopt;
    }
    const std::string spelled = '<' + included->mPath;
    const bool isMet
        = std::ranges::any_of(beginnings, [&](const std::string_view with) { return spelled.starts_with(with); });
    return isMet ? std::optional(included->mPath) : std::nullopt;
}

std::optional<std::string> spelled(const std::string_view code, const std::string_view name) {
    return code.find(name) != std::string_view::npos ? std::optional<std::string>(name) : std::nullopt;
}

std::string joined(const std::vector<std::string>& lines) {
    std::string all;
    for (const std::string& line : lines) {
        all += line + '\n';
    }
    return all;
}

const std::vector<std::string>& SourceTree::linesOf(const std::filesystem::path& file) {
    const std::filesystem::path normal = file.lexically_normal();
    const auto found = mLines.find(normal);
    if (found != mLines.end()) {
        return found->second;
    }

    std::vector<std::string>& lines = mLines[normal];
    std::ifstream in(normal);
    for (std::string line; std::getline(in, line);) {
        lines.push_back(line);
    }
    return lines;
}

const std::vector<std::filesystem::path>& SourceTree::filesUnder(const std::filesystem::path& place) {
    const auto found = mListings.find(place);
    if (found != mListings.end()) {
        return found->second;
    }

    std::vector<std::filesystem::path>& files = mListings[place];
    for (const std::filesystem::directory_entry& entry : std::filesystem::recursive_directory_iterator(place)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path().lexically_normal());
        }
    }
    std::ranges::sort(files);
    return files;
}

void PrintTo(const LineRule& rule, std::ostream* out) {
    *out << rule.mName;
}

std::string nameOfRule(const ::testing::TestParamInfo<LineRule>& info) {
    return std::string(info.param.mName);
}

std::vector<Library> readLibraries() {
    std::vector<Library> libraries;
    std::ifstream in{ std::filesystem::path(OPENMW_LIBRARIES) };
    for (std::string line; std::getline(in, line);) {
        std::vector<std::string> fields;
        std::istringstream split(line);
        for (std::string field; std::getline(split, field, ';');) {
            fields.push_back(field);
        }
        if (fields.size() < 2) {
            continue;
        }
        libraries.push_back(
            Library{ .mTarget = fields[0],
                .mFolder = fields[1],
                .mDepends = std::vector<std::string>(
                    fields.begin() + std::min<std::ptrdiff_t>(3, std::ssize(fields)), fields.end()
                ) }
        );
    }
    return libraries;
}

void SourceTreeFixture::expectHolds(const LineRule& rule) {
    ASSERT_TRUE(rule.mMatch(rule.mExample).has_value()) << "the rule finds nothing in its own example";

    std::vector<std::string> found;
    std::set<std::string, std::less<>> metFiles;
    std::set<std::string, std::less<>> metNames;
    for (const std::filesystem::path& place : rule.mPlaces) {
        for (const std::filesystem::path& file : sTree->filesUnder(place)) {
            if (!rule.mExtensions.contains(genericName(file.extension()))) {
                continue;
            }
            const std::string name = Files::pathToUnicodeString(file.filename());
            const std::vector<std::string>& lines = sTree->linesOf(file);
            for (std::size_t at = 0; at < lines.size(); ++at) {
                const std::optional<std::string> broken = rule.mMatch(codeOf(lines[at]));
                if (!broken.has_value()) {
                    continue;
                }
                if (rule.mAllowedFiles.contains(name)) {
                    metFiles.insert(name);
                } else if (rule.mAllowedNames.contains(*broken)) {
                    metNames.insert(*broken);
                } else {
                    found.push_back(
                        genericName(file.lexically_relative(sourceRoot())) + ':' + std::to_string(at + 1) + ": "
                        + std::string(codeOf(lines[at]))
                    );
                }
            }
        }
    }

    EXPECT_TRUE(found.empty()) << rule.mFix << ", or allow the file in the rule with the reason:\n" << joined(found);
    for (const std::string& allowed : rule.mAllowedFiles) {
        EXPECT_TRUE(metFiles.contains(allowed)) << allowed << " is allowed and breaks nothing: drop it";
    }
    for (const std::string& allowed : rule.mAllowedNames) {
        EXPECT_TRUE(metNames.contains(allowed)) << allowed << " is allowed and met nowhere: drop it";
    }
}
} // namespace TestingOpenMW
