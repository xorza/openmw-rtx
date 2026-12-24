#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "crashanswering.hpp"

namespace Crash
{
    /// What starts this executable as a monitor rather than as the game.
    inline constexpr std::string_view sMonitorSwitch = "--crash-monitor";

    /// The value of `--name=value` in `argument`, `name` with its dashes, or nothing where it is not that option.
    std::optional<std::string_view> optionValue(std::string_view argument, std::string_view name);

    /// **What the game tells its monitor**, on the command line it starts it with: both halves in
    /// one place, so what the game writes is what the monitor reads.
    struct MonitorArguments
    {
        /// The game's process id, which names the page they share: nought where the command line
        /// named none.
        std::uint32_t mClient = 0;

        /// The application's name, read off Crashpad's own `product` annotation, which the game
        /// starts the monitor with (`Settings::mApplication`): not written a second time.
        std::string mApplication;

        std::string mIssues;

        /// `Settings::mAnswering`.
        Answering mAnswering = AskThePlayer{};

        /// Where Crashpad keeps the reports: its own `--database`, which the game does not write
        /// and the monitor reads and leaves for Crashpad.
        std::filesystem::path mDatabase;

        /// The arguments the game adds to Crashpad's, the switch first. Paths are UTF-8, which
        /// Crashpad hands on as they are and widens on Windows.
        std::vector<std::string> write() const;

        /// The monitor's arguments out of `arguments`, a whole command line in UTF-8, and the rest
        /// of it, Crashpad's, `argv[0]` first, into `handler`. Nothing of the game's is left in
        /// `handler`, since Crashpad refuses an option it does not know.
        static MonitorArguments read(std::span<const std::string> arguments, std::vector<std::string>& handler);
    };
}
