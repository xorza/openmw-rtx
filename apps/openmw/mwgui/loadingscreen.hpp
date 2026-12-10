#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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
        void setLabel(std::string_view label, bool important) override;
        void setNote(std::string_view note) override;
        void loadingOn() override;
        void loadingOff() override;
        void setStages(const std::vector<Loading::Stage>& stages) override;
        void startStage() override;
        void setItems(std::size_t count, Loading::ItemBar bar) override;
        void startItem(std::string_view name, std::size_t range) override;
        void setProgressRange(std::size_t range) override;
        void setProgress(std::size_t value) override;
        void increaseProgress(std::size_t increase = 1) override;

        void setVisible(bool visible) override;

        double getTargetFrameRate() const;

        /// Upstream's request to keep the next frame as the background of the loading screen after it, which
        /// `MWRender::Renderer::freezeFrame` already is: it reads the last frame drawn when the screen comes up.
        void copyNextFrame();

    private:
        enum class TextPart
        {
            Stage,
            Label,
            Counter,
            Item,
        };

        struct TextBoxParts
        {
            MyGUI::TextBox* mTextBox;
            std::vector<TextPart> mParts;
        };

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
        std::size_t mProgressRange = 0;

        std::vector<Loading::Stage> mStages;
        std::size_t mStartedStages = 0;

        std::string mLabel;

        std::string mItemName;
        std::size_t mStartedItems = 0;
        std::size_t mItemCount = 0;
        Loading::ItemBar mItemBar = Loading::ItemBar::PerItem;

        std::vector<TextBoxParts> mTextBoxParts;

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

        void findTextBoxParts(MyGUI::Widget* widget);
        static std::optional<TextPart> parseTextPart(std::string_view name);
        std::string getText(const std::vector<TextPart>& parts) const;
        void updateText();
        void clearItems();

        float getBarFill() const;
        void updateProgressBar();

        void draw();
    };

}
