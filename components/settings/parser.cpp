#include "parser.hpp"

#include <cstddef>
#include <filesystem>
#include <format>
#include <optional>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>

#include <components/common/language/result.hpp>
#include <components/common/text/algorithm.hpp>
#include <components/debug/debuglog.hpp>
#include <components/disk/filesystem.hpp>
#include <components/files/conversion.hpp>
#include <components/platform/wholefile.hpp>

#include "base64.hpp"

namespace {
/// What `file` holds with its lines ended as Linux ends them, and nothing where it is not there.
Result<std::string, std::error_code> readText(Disk::FileSystem& disk, const std::filesystem::path& file) {
    std::string text;
    if (const Result<void, Platform::IoError> read = disk.readWhole(file, text, Platform::sUnbounded);
        !read.isOk() && read.error().mFailure != Platform::IoFailure::NotFound) {
        return Err{ read.error().mCode };
    }
    std::erase(text, '\r');
    return text;
}
} // namespace

void Settings::SettingsFileParser::loadSettingsFile(
    Disk::FileSystem& disk,
    const std::filesystem::path& file,
    CategorySettingValueMap& settings,
    bool base64Encoded,
    bool overrideExisting
) {
    mFile = file;
    Result<std::string, std::error_code> read = readText(disk, file);
    if (!read.isOk()) {
        throw std::system_error(read.error(), "Failed to read the settings in " + Files::pathToUnicodeString(file));
    }
    std::string text = std::move(read.value());
    if (base64Encoded) {
        std::optional<std::string> decodedString = Settings::decodeBase64(text);
        if (!decodedString) {
            fail("Could not decode Base64 file");
        }
        text = *std::move(decodedString);
    }
    std::istringstream stream(std::move(text));

    Log(Debug::Info) << "Loading settings file: " << file;
    std::string currentCategory;
    mLine = 0;
    while (!stream.eof() && !stream.fail()) {
        ++mLine;
        std::string line;
        std::getline(stream, line);

        std::size_t i = 0;
        if (!skipWhiteSpace(i, line)) {
            continue;
        }

        if (line[i] == '#') { // skip comment
            continue;
        }

        if (line[i] == '[') {
            std::size_t end = line.find(']', i);
            if (end == std::string::npos) {
                fail("unterminated category");
            }

            currentCategory = line.substr(i + 1, end - (i + 1));
            Common::trim(currentCategory);
            i = end + 1;
        }

        if (!skipWhiteSpace(i, line)) {
            continue;
        }

        if (currentCategory.empty()) {
            fail("empty category name");
        }

        std::size_t settingEnd = line.find('=', i);
        if (settingEnd == std::string::npos) {
            fail("unterminated setting name");
        }

        std::string setting = line.substr(i, (settingEnd - i));
        Common::trim(setting);

        std::size_t valueBegin = settingEnd + 1;
        std::string value = line.substr(valueBegin);
        Common::trim(value);

        if (overrideExisting) {
            settings[std::make_pair(currentCategory, setting)] = std::move(value);
        } else if (settings.insert(std::make_pair(std::make_pair(currentCategory, setting), value)).second == false) {
            fail(std::format("duplicate setting: [{}] {}", currentCategory, setting));
        }
    }
}

void Settings::SettingsFileParser::saveSettingsFile(
    Disk::FileSystem& disk,
    const std::filesystem::path& file,
    const CategorySettingValueMap& settings
) {
    using CategorySettingStatusMap = std::map<CategorySetting, bool>;

    // No options have been written to the file yet.
    CategorySettingStatusMap written;
    for (const auto& setting : settings) {
        written[setting.first] = false;
    }

    // Have we substantively changed the settings file?
    bool changed = false;

    // Were there any lines at all in the file?
    bool existing = false;

    // Is an entirely blank line queued to be added?
    bool emptyLineQueued = false;

    // The category/section we're currently in.
    std::string currentCategory;

    // Open the existing settings.cfg file to copy comments.  This might not be the same file
    // as the output file if we're copying the setting from the default settings.cfg for the
    // first time.  A minor change in API to pass the source file might be in order here.
    Result<std::string, std::error_code> read = readText(disk, file);
    if (!read.isOk()) {
        Log(Debug::Error) << "Failed to read settings file " << file
                          << ", so it is not written: " << read.error().message();
        return;
    }
    std::istringstream istream(std::move(read.value()));

    // Create a new string stream to write the current settings to.  It's likely that the
    // input file and the output file are the same, so this stream serves as a temporary file
    // of sorts.  The setting files aren't very large so there's no performance issue.
    std::stringstream ostream;

    // For every line in the input file...
    while (!istream.eof() && !istream.fail()) {
        std::string line;
        std::getline(istream, line);

        // The current character position in the line.
        std::size_t i = 0;

        // An empty line was queued.
        if (emptyLineQueued) {
            emptyLineQueued = false;
            // We're still going through the current category, so we should copy it.
            if (currentCategory.empty() || istream.eof() || line[i] != '[') {
                ostream << std::endl;
            }
        }

        // Don't add additional newlines at the end of the file otherwise.
        if (istream.eof()) {
            continue;
        }

        // Queue entirely blank lines to add them if desired.
        if (!skipWhiteSpace(i, line)) {
            emptyLineQueued = true;
            continue;
        }

        // There were at least some comments in the input file.
        existing = true;

        // Copy comments.
        if (line[i] == '#') {
            ostream << line << std::endl;
            continue;
        }

        // Category heading.
        if (line[i] == '[') {
            std::size_t end = line.find(']', i);
            // This should never happen unless the player edited the file while playing.
            if (end == std::string::npos) {
                ostream << "# unterminated category: " << line << std::endl;
                changed = true;
                continue;
            }

            if (!currentCategory.empty()) {
                // Ensure that all options in the current category have been written.
                for (auto& entry : written) {
                    if (entry.second == false && entry.first.first == currentCategory) {
                        Log(Debug::Verbose) << "Added new setting: [" << currentCategory << "] " << entry.first.second
                                            << " = " << settings.at(entry.first);
                        ostream << entry.first.second << " = " << settings.at(entry.first) << std::endl;
                        entry.second = true;
                        changed = true;
                    }
                }
                // Add an empty line after the last option in a category.
                ostream << std::endl;
            }

            // Update the current category.
            currentCategory = line.substr(i + 1, end - (i + 1));
            Common::trim(currentCategory);

            // Write the (new) current category to the file.
            ostream << "[" << currentCategory << "]" << std::endl;
            // Log(Debug::Verbose) << "Wrote category: " << currentCategory;

            // A setting can apparently follow the category on an input line.  That's rather
            // inconvenient, since it makes it more likely to have duplicative sections,
            // which our algorithm doesn't like.  Do the best we can.
            i = end + 1;
        }

        // Truncate trailing whitespace, since we're changing the file anayway.
        if (!skipWhiteSpace(i, line)) {
            continue;
        }

        // If we've found settings before the first category, something's wrong.  This
        // should never happen unless the player edited the file while playing, since
        // the loadSettingsFile() logic rejects it.
        if (currentCategory.empty()) {
            ostream << "# empty category name: " << line << std::endl;
            changed = true;
            continue;
        }

        // Which setting was at this location in the input file?
        std::size_t settingEnd = line.find('=', i);
        // This should never happen unless the player edited the file while playing.
        if (settingEnd == std::string::npos) {
            ostream << "# unterminated setting name: " << line << std::endl;
            changed = true;
            continue;
        }
        std::string setting = line.substr(i, (settingEnd - i));
        Common::trim(setting);

        // Get the existing value so we can see if we've changed it.
        std::size_t valueBegin = settingEnd + 1;
        std::string value = line.substr(valueBegin);
        Common::trim(value);

        // Construct the setting map key to determine whether the setting has already been
        // written to the file.
        CategorySetting key = std::make_pair(currentCategory, setting);
        auto finder = written.find(key);

        // Ideally, we'd absorb setting file changes at runtime by subscribing to filesystem
        // notifications, but alas, we do not do that yet.
        if (finder == written.end()) {
            ostream << "# ignoring setting modified while the program was running: " << line << std::endl;
            changed = true;
            continue;
        }

        // Write the current value of the setting to the file.  The key must exist in the
        // settings map because of how written was initialized and finder != end().
        ostream << setting << " = " << settings.at(key) << std::endl;
        // Mark that setting as written.
        finder->second = true;
        // Did we really change it?
        if (value != settings.at(key)) {
            Log(Debug::Verbose) << "Changed setting: [" << currentCategory << "] " << setting << " = "
                                << settings.at(key);
            changed = true;
        }
        // No need to write the current line, because we just emitted a replacement.

        // Curiously, it appears that comments at the ends of lines with settings are not
        // allowed, and the comment becomes part of the value.  Was that intended?
    }

    // Ensure that all options in the current category have been written.  We must complete
    // the current category at the end of the file before moving on to any new categories.
    for (auto& entry : written) {
        if (entry.second == false && entry.first.first == currentCategory) {
            Log(Debug::Verbose) << "Added new setting: [" << entry.first.first << "] " << entry.first.second << " = "
                                << settings.at(entry.first);
            ostream << entry.first.second << " = " << settings.at(entry.first) << std::endl;
            entry.second = true;
            changed = true;
        }
    }

    // If there was absolutely nothing in the file (or more likely the file didn't
    // exist), start the newly created file with a helpful comment.
    if (!existing) {
        const std::string filename = Files::pathToUnicodeString(file.filename());
        ostream << "# This is the OpenMW user '" << filename << "' file.  This file only contains" << std::endl;
        ostream << "# explicitly changed settings.  If you would like to revert a setting" << std::endl;
        ostream << "# to its default, simply remove it from this file." << std::endl;

        if (filename == "settings.cfg") {
            ostream << "# For available settings, see the file 'files/settings-default.cfg' in our source repo or the "
                       "documentation at:"
                    << std::endl;
            ostream << "#" << std::endl;
            ostream << "#   https://openmw.readthedocs.io/en/master/reference/modding/settings/index.html" << std::endl;
        }
    }

    // We still have one more thing to do before we're completely done writing the file.
    // It's possible that there are entirely new categories, or that the input file had
    // disappeared completely, so we need ensure that all settings are written to the file
    // regardless of those issues.
    for (auto& entry : written) {
        // If the setting hasn't been written yet.
        if (entry.second == false) {
            // If the catgory has changed, write a new category header.
            if (entry.first.first != currentCategory) {
                currentCategory = entry.first.first;
                Log(Debug::Verbose) << "Created new setting section: " << entry.first.first;
                ostream << std::endl;
                ostream << "[" << currentCategory << "]" << std::endl;
            }
            Log(Debug::Verbose) << "Added new setting: [" << entry.first.first << "] " << entry.first.second << " = "
                                << settings.at(entry.first);
            // Then write the setting.  No need to mark it as written because we're done.
            ostream << entry.first.second << " = " << settings.at(entry.first) << std::endl;
            changed = true;
        }
    }

    // Now install the newly written file in the requested place.
    if (changed) {
        Log(Debug::Info) << "Updating settings file: " << file;
        // Written whole and synced, so a crash or a full disk leaves the old file and never a part.
        const Result<void, Platform::IoError> saved
            = disk.writeWhole(file, ostream.view(), Platform::Durability::Synced);
        if (!saved.isOk() && saved.error().mFailure == Platform::IoFailure::NotDurable) {
            Log(Debug::Warning) << "Wrote settings file " << file
                                << ", which the system could not confirm on the disk: "
                                << saved.error().mCode.message();
        } else if (!saved.isOk()) {
            Log(Debug::Error) << "Failed to write settings file " << file << ": " << saved.error().mCode.message();
        }
    }
}

bool Settings::SettingsFileParser::skipWhiteSpace(std::size_t& i, std::string& str) {
    while (i < str.size() && std::isspace(str[i], std::locale::classic())) {
        ++i;
    }
    return i < str.size();
}

[[noreturn]] void Settings::SettingsFileParser::fail(const std::string& message) {
    std::stringstream error;
    error << "Error on line " << mLine << " in " << Files::pathToUnicodeString(mFile) << ":\n" << message;
    throw std::runtime_error(error.str());
}
