#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>

namespace Vitals {
class Board;
struct Block;
struct Moment;

/// A line for the log, and how grave it is.
struct Telling {
    Weight mWeight;
    std::string mText;
};

/// Whether the log tells what was raised.
enum class Speaks : std::uint8_t {
    InTheLog,

    /// Somebody else takes it from the board: a tour, which places each where it was met.
    Never,
};

/// **What of the board a player's log gets** (`docs/vitals.md`, "The log speaks when a player would have noticed"): a
/// fault or a cost as its flag asks, and the signs beside it, which are never told alone. The one reader of what was
/// raised, where it speaks.
class Teller {
public:
    Teller(Board& board, Speaks speaks);
    ~Teller();

    Teller(const Teller&) = delete;
    Teller& operator=(const Teller&) = delete;

    /// What was raised since it was last asked, in lines, once the board was sampled at `now`.
    void tell(std::chrono::steady_clock::time_point now, std::vector<Telling>& into);

    /// What is left to tell, and how the session went.
    void finish(std::vector<Telling>& into);

    /// How long one line of a `Said::TenSeconds` flag stands for.
    static constexpr std::chrono::seconds sWindow{ 10 };

    /// How many faults and costs are told apart at most; what comes past it is in the session's counts alone.
    static constexpr std::size_t sToldMost = 512;

    /// How far into a session it is taken to hold what it will keep holding, which its end is compared with.
    static constexpr std::chrono::minutes sSettled{ 10 };

private:
    /// A flag told at most once a window: the worst that came in since its last line.
    struct Window {
        const Flag* mFlag;
        std::chrono::steady_clock::time_point mTold;
        std::optional<double> mWorst{};
        std::uint64_t mTimes = 0;
        std::string mText{};
    };

    std::string textOf(const Incident& incident);
    void tellOnce(const Incident& incident, std::vector<Telling>& into);
    void tellWorst(const Incident& incident, std::chrono::steady_clock::time_point now, std::vector<Telling>& into);
    static void close(Window& window, std::vector<Telling>& into);

    Board& mBoard;
    Speaks mSpeaks;
    std::unique_ptr<Block> mCopy;
    std::vector<Incident> mRaised;
    std::set<std::pair<const Flag*, std::string>> mTold;
    std::vector<Window> mWindows;

    std::optional<std::chrono::steady_clock::time_point> mBegan;
    std::unique_ptr<Moment> mSettled;
};
} // namespace Vitals
