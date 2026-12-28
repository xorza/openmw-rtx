#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <gtest/gtest.h>

#include <boost/program_options/errors.hpp>
#include <boost/program_options/options_description.hpp>
#include <boost/program_options/parsers.hpp>
#include <boost/program_options/value_semantic.hpp>
#include <boost/program_options/variables_map.hpp>

#include <apps/rtxtool/instruments/numberof.hpp>
#include <apps/rtxtool/line/numbervalue.hpp>

namespace RtxTool
{
    namespace
    {
        namespace bpo = boost::program_options;

        /// `--x` read through `semantic` off one line, or the refusal Boost reports.
        template <class T>
        std::string readOne(bpo::value_semantic* semantic, const std::string& argument, T& into)
        {
            bpo::options_description options;
            options.add_options()("x", semantic, "");
            const std::vector<std::string> line{ "--x=" + argument };
            try
            {
                bpo::variables_map variables;
                bpo::store(bpo::command_line_parser(line).options(options).run(), variables);
                into = variables["x"].as<T>();
                return "";
            }
            catch (const bpo::error& refused)
            {
                return refused.what();
            }
        }

        /// What the help prints for `semantic`, which it takes, as an option's description does.
        std::string nameOf(const bpo::value_semantic* semantic)
        {
            return std::unique_ptr<const bpo::value_semantic>(semantic)->name();
        }

        /// The whole text or nothing: a value somebody typed for one field is the number and nothing
        /// after it, and still a finite one.
        TEST(RtxNumberValueTest, aNumberIsTheWholeTextOrNothing)
        {
            EXPECT_EQ(numberOf<double>("1.5"), 1.5);
            EXPECT_EQ(numberOf<double>("-2e3"), -2000.0);
            for (const std::string_view spelled : { "1.5x", "1e", "0x10", " 1", "1 ", "inf", "nan", "" })
                EXPECT_EQ(numberOf<double>(spelled), std::nullopt) << spelled;

            EXPECT_EQ(numberOf<std::int32_t>("42"), 42);
            EXPECT_EQ(numberOf<std::int32_t>("42px"), std::nullopt);
            EXPECT_EQ(numberOf<std::uint32_t>("-1"), std::nullopt);
        }

        /// **One rule for a number the line gives**: the whole text, a finite number, inside the range the
        /// option states, and the help prints that range where Boost prints `arg` (Boost's own reader
        /// takes `nan` and `inf`).
        TEST(RtxNumberValueTest, aNumberIsTheWholeTextFiniteAndInsideItsRange)
        {
            float read = -1.0f;
            EXPECT_EQ(readOne(number(between(0.0f, 1.0f)), "0.25", read), "");
            EXPECT_EQ(read, 0.25f);
            EXPECT_EQ(readOne(number(between(0.0f, 1.0f)), "1", read), "") << "a closed end is in";

            for (const char* refused : { "nan", "inf", "5", "-0.5", "0.5x", " 0.5", "+0.5", "" })
                EXPECT_NE(readOne(number(between(0.0f, 1.0f)), refused, read), "") << refused;
            EXPECT_EQ(readOne(number(between(0.0f, 1.0f)), "5", read),
                "the argument ('5') for option '--x' is not a number 0..1");

            EXPECT_NE(readOne(number(atLeast(0.0f, true)), "0", read), "") << "an open end is out";
            EXPECT_NE(readOne(number(between(0.0f, 24.0f, true)), "24", read), "");

            std::uint32_t count = 0;
            EXPECT_EQ(readOne(number(anyNumber<std::uint32_t>()), "12", count), "");
            EXPECT_EQ(count, 12u);
            EXPECT_NE(readOne(number(anyNumber<std::uint32_t>()), "-1", count), "");
            EXPECT_NE(readOne(number(anyNumber<std::uint32_t>()), "1.5", count), "");

            EXPECT_EQ(nameOf(number(between(0.0f, 1.0f))), "0..1");
            EXPECT_EQ(nameOf(number(atLeast(0.0f, true))), ">0");
            EXPECT_EQ(nameOf(number(atLeast(0.0f))), ">=0");
            EXPECT_EQ(nameOf(number(between(0.0f, 24.0f, true))), "0..<24");
            EXPECT_EQ(nameOf(number(anyNumber<float>())), "number");

            // An open end at the type's own limit is a bound all the same: `--frames` stops one short
            // of the count that means a window, and said "number" where it refused one.
            const std::uint32_t most = std::numeric_limits<std::uint32_t>::max();
            EXPECT_EQ(nameOf(number(between(0u, most, true))), "<4294967295");
            EXPECT_EQ(readOne(number(between(0u, most, true)), "4294967295", count),
                "the argument ('4294967295') for option '--x' is not a number <4294967295");
            EXPECT_EQ(nameOf(number(between(0.0f, 1.0f))->default_value(0.5f)), "0..1 (=0.5)")
                << "and the default beside it, as Boost prints one";
        }
    }
}
