#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include <gtest/gtest.h>

#include <components/settings/base64.hpp>
#include <components/testing/base64.hpp>

namespace Settings {
namespace {
struct Spelled {
    std::string_view mBytes;
    std::string_view mText;
};

/// RFC 4648's own vectors (section 10), and every bit of three bytes in the alphabet's last two characters.
TEST(Base64Test, bytesAndTheirTextAreEachOthers) {
    constexpr Spelled cases[] = {
        { "", "" },
        { "f", "Zg==" },
        { "fo", "Zm8=" },
        { "foo", "Zm9v" },
        { "foob", "Zm9vYg==" },
        { "fooba", "Zm9vYmE=" },
        { "foobar", "Zm9vYmFy" },
        { "\xfb\xff\xbf", "+/+/" },
    };
    for (const auto& [bytes, text] : cases) {
        EXPECT_EQ(decodeBase64(text), std::optional<std::string>(bytes)) << text;
        EXPECT_EQ(TestingOpenMW::encodeBase64(bytes), text);
    }

    std::string every;
    for (std::size_t value = 0; value < 256; ++value) {
        every += static_cast<char>(value);
    }
    EXPECT_EQ(decodeBase64(TestingOpenMW::encodeBase64(every)), every);
}

TEST(Base64Test, whatIsNoBase64IsRefused) {
    // A length no four characters come to, one outside the alphabet at each place of a group, a byte past 127, a line's
    // end, the address-safe alphabet's, and padding where it is no end or more than two.
    for (const std::string_view text : { "Z", "Zg", "Zg=", "Zg===", "!m9v", "Z!9v", "Zm!v", "Zm9!", "Zm9\xff",
             "Zm\x80v", "Zm9\n", "Zm9v\n", "-_-_", "Zg==Zm9v", "Z=9v", "=m9v", "Zm=v", "Z===", "====", "Zm9v====" }) {
        EXPECT_EQ(decodeBase64(text), std::nullopt) << text;
    }
    EXPECT_EQ(decodeBase64(std::string_view("Zm9\0", 4)), std::nullopt);
}
} // namespace
} // namespace Settings
