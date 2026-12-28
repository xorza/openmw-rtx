#pragma once

#include <stdexcept>

namespace RtxTool
{
    /// A line the tool cannot mean: a value no option takes, or two that answer one question. A usage error, which
    /// ends the run `ExitStatus::Refused` as an option nobody declared does.
    class LineRefused : public std::runtime_error
    {
    public:
        using std::runtime_error::runtime_error;
    };
}
