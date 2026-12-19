#pragma once

#include <cstdint>

#include "timeadvancer.hpp"
#include "windowbase.hpp"

namespace MWGui
{
    class JailScreen : public WindowBase
    {
    public:
        JailScreen();
        void goToJail(std::int32_t days);

        void onFrame(float dt) override;

        bool exit() override { return false; }

        std::string_view getWindowIdForLua() const override { return "JailScreen"; }

    private:
        std::int32_t mDays;
        std::int32_t mDaysServed;

        float mBarProgress;
        float mFadeTimeRemaining;

        MyGUI::ScrollBar* mProgressBar{};

        void updateFadeOut(float dt);
        void onJailProgressChanged(std::int32_t cur, std::int32_t total);
        void updateProgressBar();
        void serveDay();
        void onJailFinished();

        TimeAdvancer mTimeAdvancer;
    };
}
