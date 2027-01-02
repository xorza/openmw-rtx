#include "teller.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <components/vitals/block.hpp>
#include <components/vitals/board.hpp>
#include <components/vitals/describe.hpp>
#include <components/vitals/flag.hpp>
#include <components/vitals/incident.hpp>

namespace Vitals {
Teller::Teller(Board& board, const Speaks speaks)
    : mBoard(board)
    , mSpeaks(speaks)
    , mCopy(std::make_unique<Block>()) {}

Teller::~Teller() = default;

std::string Teller::textOf(const Incident& incident) {
    std::string text(incident.mFlag->mName.getText());
    if (!incident.mSubject.empty()) {
        text += std::format(" \"{}\"", incident.mSubject);
    }
    if (!incident.mNote.empty()) {
        text += ": " + incident.mNote;
    }
    mBoard.copy(*mCopy);
    if (const std::string signs = describeSigns(*mCopy, incident.mLast); !signs.empty()) {
        text += "\n    Just before: " + signs;
    }
    return text;
}

void Teller::tellOnce(const Incident& incident, std::vector<Telling>& into) {
    if (mTold.size() < sToldMost && mTold.emplace(incident.mFlag, incident.mSubject).second) {
        into.push_back({ .mWeight = incident.mFlag->mWeight, .mText = textOf(incident) });
    }
}

void Teller::tellWorst(
    const Incident& incident,
    const std::chrono::steady_clock::time_point now,
    std::vector<Telling>& into
) {
    const auto window = std::ranges::find(mWindows, incident.mFlag, &Window::mFlag);
    if (window == mWindows.end()) {
        into.push_back({ .mWeight = incident.mFlag->mWeight, .mText = textOf(incident) });
        mWindows.push_back({ .mFlag = incident.mFlag, .mTold = now });
        return;
    }
    window->mTimes += incident.mTimes;
    if (!window->mWorst.has_value() || incident.mWorst > *window->mWorst) {
        window->mWorst = incident.mWorst;
        window->mText = textOf(incident);
    }
}

void Teller::close(Window& window, std::vector<Telling>& into) {
    std::string text = std::exchange(window.mText, {});
    if (window.mTimes > 1) {
        text = std::format("The worst of {} times: {}", window.mTimes, text);
    }
    into.push_back({ .mWeight = window.mFlag->mWeight, .mText = std::move(text) });
    window.mWorst.reset();
    window.mTimes = 0;
}

void Teller::tell(const std::chrono::steady_clock::time_point now, std::vector<Telling>& into) {
    if (mSpeaks == Speaks::InTheLog) {
        mBoard.takeRaised(mRaised);
    }
    for (const Incident& incident : mRaised) {
        if (incident.mFlag->mWeight == Weight::Sign) {
            continue;
        }
        switch (incident.mFlag->mSaid) {
            case Said::Once:
                tellOnce(incident, into);
                break;
            case Said::TenSeconds:
                tellWorst(incident, now, into);
                break;
            case Said::Already:
                break;
        }
    }

    std::erase_if(mWindows, [&](Window& window) {
        if (now - window.mTold < sWindow) {
            return false;
        }
        if (!window.mWorst.has_value()) {
            return true;
        }
        close(window, into);
        window.mTold = now;
        return false;
    });

    if (!mBegan.has_value()) {
        mBegan = now;
    }
    if (mSettled == nullptr && now - *mBegan >= sSettled) {
        mBoard.copy(*mCopy);
        mSettled = std::make_unique<Moment>(newestOf(mCopy->mSeconds));
    }
}

void Teller::finish(std::vector<Telling>& into) {
    for (Window& window : mWindows) {
        if (window.mWorst.has_value()) {
            close(window, into);
        }
    }
    mWindows.clear();

    mBoard.copy(*mCopy);
    if (std::string counts = describeCounts(*mCopy); !counts.empty()) {
        into.push_back({ .mWeight = Weight::Sign, .mText = "Over the session: " + std::move(counts) });
    }
    if (mSettled != nullptr) {
        if (std::string grown = describeGrowth(*mCopy, *mSettled); !grown.empty()) {
            into.push_back({ .mWeight = Weight::Sign, .mText = "Grown since ten minutes in: " + std::move(grown) });
        }
    }
}
} // namespace Vitals
