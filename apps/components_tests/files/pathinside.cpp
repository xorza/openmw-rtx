#include <array>
#include <filesystem>
#include <optional>
#include <string_view>

#include <gtest/gtest.h>

#include <components/files/conversion.hpp>
#include <components/files/pathinside.hpp>

namespace Files
{
    namespace
    {
        /// **An archive's file stands inside the folder it is unpacked to, or nowhere**: a name that climbs out has no
        /// place, by either slash, one that climbs no further than it went down stays, and one that begins at a root
        /// begins at the folder. One that names a folder is no file's, and has none either.
        TEST(FilesPathInsideTest, aNameThatLeadsOutOfTheFolderHasNoPlace)
        {
            struct Case
            {
                std::string_view mName;
                std::optional<std::string_view> mPlace;
            };
            constexpr std::array sCases{
                Case{ "a.wav", "out/a.wav" },
                Case{ "Data\\Sound/Fx\\a.wav", "out/Data/Sound/Fx/a.wav" },
                Case{ "Data/a..b", "out/Data/a..b" },
                Case{ "..a", "out/..a" },
                Case{ "...", "out/..." },
                Case{ "./Data//.\\a.wav", "out/Data/a.wav" },
                Case{ "Data/Sound/../a.wav", "out/Data/a.wav" },
                Case{ "Data/../a.wav", "out/a.wav" },
                Case{ "/etc/a.wav", "out/etc/a.wav" },
                Case{ "\\\\host\\a.wav", "out/host/a.wav" },
                Case{ "Zvuk/\xc5\xa1.wav", "out/Zvuk/\xc5\xa1.wav" },
                Case{ "../a.wav", std::nullopt },
                Case{ "..\\a.wav", std::nullopt },
                Case{ "/../a.wav", std::nullopt },
                Case{ "Data/../../a.wav", std::nullopt },
                Case{ "Data/../../out/a.wav", std::nullopt },
                Case{ "", std::nullopt },
                Case{ "/", std::nullopt },
                Case{ ".", std::nullopt },
                Case{ "..", std::nullopt },
                Case{ "Data/", std::nullopt },
                Case{ "Data\\.", std::nullopt },
                Case{ "Data/Sound/..", std::nullopt },
            };
            for (const Case& named : sCases)
            {
                SCOPED_TRACE(named.mName);
                const std::optional<std::filesystem::path> place = pathInside("out", named.mName);
                ASSERT_EQ(place.has_value(), named.mPlace.has_value());
                if (place.has_value())
                    EXPECT_EQ(*place, pathFromUnicodeString(*named.mPlace));
            }
        }

        /// A drive is a folder's name but on Windows, where it would take the place of the folder unpacked to.
        TEST(FilesPathInsideTest, aDriveNeverTakesTheFoldersPlace)
        {
            for (const std::string_view name : { "C:/a.wav", "C:a.wav", "Data/C:\\a.wav" })
            {
                const std::optional<std::filesystem::path> place = pathInside("out", name);
                EXPECT_EQ(place.has_value(), !std::filesystem::path("C:").has_root_name()) << name;
                if (place.has_value())
                    EXPECT_EQ(*place->begin(), "out") << name;
            }
        }
    }
}
