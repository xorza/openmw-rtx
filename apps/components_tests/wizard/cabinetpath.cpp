#include <array>
#include <optional>

#include <gtest/gtest.h>

#include <QDir>
#include <QString>

#include <apps/wizard/unshield/cabinetpath.hpp>

namespace Wizard
{
    namespace
    {
        /// **A cabinet's file stands inside the folder it is unpacked to, or nowhere**: whichever of its three names
        /// climbs, by either separator, and one that climbs no further than it went down stays. One that names a folder
        /// is no file's, and has none either.
        TEST(WizardCabinetPathTest, aNameThatLeadsOutOfTheDestinationHasNoPath)
        {
            struct Case
            {
                const char* mGroup{};
                const char* mDirectory{};
                const char* mFile{};
                std::optional<QString> mPath;
            };
            const std::array cases{
                Case{ "Data", "Sound\\Fx", "a.wav", "/to/Data/Sound/Fx/a.wav" },
                Case{ "", "", "a.wav", "/to/a.wav" },
                Case{ "Data", "", "a..b", "/to/Data/a..b" },
                Case{ "Data", "", "..a", "/to/Data/..a" },
                Case{ "", "", "..a", "/to/..a" },
                Case{ "Data", "Sound/..", "a.wav", "/to/Data/a.wav" },
                Case{ "Data", "..", "a.wav", "/to/a.wav" },
                Case{ "", "/etc", "a.wav", "/to/etc/a.wav" },
                Case{ "", "", "..", std::nullopt },
                Case{ "Data", "Sound", "", std::nullopt },
                Case{ "Data", "Sound", ".", std::nullopt },
                Case{ "Data", "Sound", "..", std::nullopt },
                Case{ "Data", "Sound", "Fx\\", std::nullopt },
                Case{ "", "", "../a.wav", std::nullopt },
                Case{ "", "", "..\\a.wav", std::nullopt },
                Case{ "", "..", "a.wav", std::nullopt },
                Case{ "..", "", "a.wav", std::nullopt },
                Case{ "Data", "..\\..", "a.wav", std::nullopt },
                Case{ "Data", "Sound", "../../../a.wav", std::nullopt },
                Case{ "", "/..", "a.wav", std::nullopt },
            };
            for (const Case& named : cases)
            {
                SCOPED_TRACE(::testing::Message() << named.mGroup << " | " << named.mDirectory << " | " << named.mFile);
                const std::optional<QString> path = cabinetPath("/to", named.mGroup, named.mDirectory, named.mFile);
                ASSERT_EQ(path.has_value(), named.mPath.has_value());
                if (path.has_value())
                    EXPECT_EQ(path->toStdString(), QDir::toNativeSeparators(*named.mPath).toStdString());
            }
        }
    }
}
