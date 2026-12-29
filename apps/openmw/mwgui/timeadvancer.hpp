#pragma once

#include <cstdint>

#include <MyGUI_Delegate.h>

namespace MWGui
{
class TimeAdvancer
{
public:
    TimeAdvancer();

    void run(std::int32_t hours, std::int32_t interruptAt = -1);
    void stop();
    void onFrame(float dt);

    std::int32_t getHours() const;
    bool isRunning() const;

    // signals
    using EventHandle_Void = MyGUI::delegates::MultiDelegate<>;
    using EventHandle_IntInt = MyGUI::delegates::MultiDelegate<std::int32_t, std::int32_t>;

    EventHandle_IntInt eventProgressChanged;
    EventHandle_Void eventInterrupted;
    EventHandle_Void eventFinished;

private:
    bool mRunning = false;

    std::int32_t mCurHour = 0;
    std::int32_t mHours = 1;
    std::int32_t mInterruptAt = -1;

    float mRemainingTime;
};
} // namespace MWGui
