#pragma once

#include <cstddef>
#include <cstdint>
#include <ios>
#include <streambuf>
#include <string>
#include <string_view>

#include "debuglog.hpp"

namespace Debug {
/// Gathers what a stream is given until its flush, and hands it on as one message.
///
/// **A message is handed on at `sMessageMost` bytes, flushed or not**, so a stream nobody flushes stays bounded. What
/// follows is the same message still, of the same level.
class LogBuffer : public std::streambuf {
public:
    static constexpr std::size_t sMessageMost = std::size_t{ 1 } << 20;

    LogBuffer() = default;
    ~LogBuffer() override = default;
    LogBuffer(const LogBuffer&) = delete;
    LogBuffer& operator=(const LogBuffer&) = delete;

protected:
    /// `text` is never empty. `level` is `All` for a message that began with none, whose text is then whole.
    virtual void write(Level level, std::string_view text) = 0;

    std::streamsize xsputn(const char* from, std::streamsize count) final;
    int_type overflow(int_type character) final;
    std::int32_t sync() final;

private:
    /// What was given since the last flush and not handed on. A message's first byte is its level (`Log`), where it is
    /// one.
    std::string mText;
    Level mLevel = All;
    bool mBegan = false;

    void handOn();
};
} // namespace Debug
