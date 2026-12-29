#pragma once

#include <cstdint>
#include <string>

namespace Compiler
{
/// \brief Location of a token in a source file

struct TokenLoc
{
    std::int32_t mColumn = 0;
    std::int32_t mLine = 0;
    std::string mLiteral;

    TokenLoc()
        : mLiteral() {}
};
} // namespace Compiler
