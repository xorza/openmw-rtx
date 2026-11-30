#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include <osg/Timer>
#include <osg/ref_ptr>

#include <components/loadinglistener/loadinglistener.hpp>

#include "windowbase.hpp"

namespace MWRender
{
    class Renderer;
}

namespace Resource
{
    class ResourceSystem;
}

namespace MWGui
{
    class BackgroundImage;

    class LoadingScreen : public WindowBase, public Loading::Listener
    {
    public:
        LoadingScreen(Resource::ResourceSystem* resourceSystem, MWRender::Renderer& renderer);
        ~LoadingScreen() override;
        LoadingScreen(const LoadingScreen&) = delete;
        LoadingScreen& operator=(const LoadingScreen&) = delete;

        /// Overridden from Loading::Listener, see the Loading::Listener documentation for usage details
        void setLabel(const std::string& label, bool important) override;
        void setNote(std::string_view note) override;
        void loadingOn() override;
        void loadingOff() override;
        void setProgressRange(std::size_t range) override;
        void setProgress(std::size_t value) override;
        void increaseProgress(std::size_t increase = 1) override;

        void setVisible(bool visible) override;

        double getTargetFrameRate() const;

        /// Upstream's request to keep the next frame as the background of the loading screen after it, which
        /// `MWRender::Renderer::freezeFrame` already is: it reads the last frame drawn when the screen comes up.
        void copyNextFrame();

    private:
        void findSplashScreens();
        bool needToDrawLoadingScreen();

        void showFrozenFrame();

        /// Shows the note, sized to its text, above the label's box, or hides it where there is none.
        void placeNote();

        Resource::ResourceSystem* mResourceSystem;
        MWRender::Renderer& mRenderer;

        double mTargetFrameRate;

        double mLastWallpaperChangeTime;
        double mLastRenderTime;
        osg::Timer mTimer;
        double mLoadingOnTime;

        bool mImportantLabel;

        std::int32_t mNestedLoadingCount;

        std::size_t mProgress;

        bool mShowWallpaper;

        MyGUI::Widget* mLoadingBox{};

        MyGUI::TextBox* mLoadingText{};
        MyGUI::ScrollBar* mProgressBar{};
        MyGUI::Widget* mNoteBox{};
        MyGUI::EditBox* mNoteText{};
        std::string mNote;
        BackgroundImage* mSplashImage{};
        BackgroundImage* mSceneImage{};

        std::vector<std::string> mSplashScreens;

        void changeWallpaper();

        void draw();
    };

}
