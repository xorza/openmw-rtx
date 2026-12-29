#pragma once

#include <cstdint>

#include "timeadvancer.hpp"
#include "windowbase.hpp"

namespace MWGui {
class JailScreen : public WindowBase {
public:
    JailScreen();
    void goToJail(std::int32_t days);

    void onFrame(float dt) override;

    bool exit() override { return false; }

    std::string_view getWindowIdForLua() const override { return "JailScreen"; }

private:
    std::int32_t mDays = 1;
    std::int32_t mDaysServed = 0;

    float mBarProgress = 0;
    float mFadeTimeRemaining = 0;

    MyGUI::ScrollBar* mProgressBar{};

    void updateFadeOut(float dt);
    void onJailProgressChanged(std::int32_t cur, std::int32_t total);
    void updateProgressBar();
    void serveDay();
    void onJailFinished();

    TimeAdvancer mTimeAdvancer;
};
} // namespace MWGui
