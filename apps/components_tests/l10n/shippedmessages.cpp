#include <cstddef>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>

#include <gtest/gtest.h>

#include <unicode/fmtable.h>
#include <unicode/locid.h>

#include <components/files/conversion.hpp>
#include <components/l10n/messagebundles.hpp>

namespace L10n
{
    namespace
    {
        /// **The interface's scale is a factor, and its label says it in whole percents in every language shipped**: a
        /// scale of 1.1 is 110%, the sign against the figure in all of them.
        TEST(L10nShippedMessagesTest, theInterfaceScaleIsSaidInPercent)
        {
            const std::filesystem::path folder
                = std::filesystem::path(OPENMW_PROJECT_SOURCE_DIR) / "files" / "data" / "l10n" / "OMWEngine";
            std::size_t languages = 0;
            for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(folder))
            {
                const std::string language = Files::pathToUnicodeString(entry.path().stem());
                icu::Locale locale(language.c_str());
                MessageBundles bundles({ locale }, locale);
                std::ifstream file(entry.path());
                bundles.load(file, locale);
                ++languages;

                for (const auto& [scale, figure] : { std::pair(0.5f, "(50%)"), std::pair(0.55f, "(55%)"),
                         std::pair(1.0f, "(100%)"), std::pair(1.1f, "(110%)"), std::pair(2.0f, "(200%)") })
                {
                    const std::string label = bundles.formatMessage(
                        "InterfaceScaleValue", std::map<std::string, icu::Formattable>{ { "value", scale } });
                    EXPECT_TRUE(label.ends_with(figure)) << language << ": " << label;
                }
            }
            EXPECT_EQ(languages, 6u);
        }
    }
}
