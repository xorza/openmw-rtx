#pragma once

#include <cstdint>
#include <deque>
#include <memory>

#include "windowbase.hpp"

namespace MWGui {
class ScreenFader;

class FadeOp {
public:
    using Ptr = std::shared_ptr<FadeOp>;

    FadeOp(ScreenFader* fader, float time, float targetAlpha, float delay);

    bool isRunning();

    void start();
    void update(float dt);
    void finish();

private:
    ScreenFader* mFader;
    float mRemainingTime;
    float mTargetTime;
    float mTargetAlpha;
    float mStartAlpha = 0.f;
    float mDelay;
    bool mRunning = false;
};

class ScreenFader : public WindowBase {
public:
    explicit ScreenFader(
        const std::string& texturePath,
        const std::string& layout = "openmw_screen_fader.layout",
        const MyGUI::FloatCoord& texCoordOverride = MyGUI::FloatCoord(0, 0, 1, 1)
    );
    ~ScreenFader() override;
    ScreenFader(const ScreenFader&) = delete;
    ScreenFader& operator=(const ScreenFader&) = delete;

    void onFrameStart(float dt);

    void fadeIn(const float time, float delay = 0);
    void fadeOut(const float time, float delay = 0);
    void fadeTo(const std::int32_t percent, const float time, float delay = 0);

    void clear() override;

    void setFactor(float factor);
    void setRepeat(bool repeat);

    void queue(float time, float targetAlpha, float delay);
    bool isEmpty();
    void clearQueue();

    void notifyAlphaChanged(float alpha);
    void notifyOperationFinished();
    float getCurrentAlpha();

private:
    void applyAlpha();

    float mCurrentAlpha = 0.f;
    float mFactor = 1.f;

    bool mRepeat = false; // repeat queued operations without removing them
    std::deque<FadeOp::Ptr> mQueue;
};
} // namespace MWGui
