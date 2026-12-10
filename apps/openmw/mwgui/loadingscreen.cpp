#include "loadingscreen.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <MyGUI_EditBox.h>
#include <MyGUI_ScrollBar.h>
#include <MyGUI_TextBox.h>
#include <MyGUI_TextIterator.h>
#include <MyGUI_Types.h>
#include <MyGUI_UString.h>
#include <osg/FrameStamp>
#include <osg/Stats>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/inputmanager.hpp>
#include <apps/openmw/mwbase/statemanager.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <apps/openmw/mwrender/renderer.hpp>
#include <components/debug/debuglog.hpp>
#include <components/misc/pathhelpers.hpp>
#include <components/misc/rng.hpp>
#include <components/misc/strings/algorithm.hpp>
#include <components/resource/resourcesystem.hpp>
#include <components/settings/values.hpp>
#include <components/vfs/manager.hpp>
#include <components/vfs/pathutil.hpp>
#include <components/vfs/recursivedirectoryiterator.hpp> // IWYU pragma: keep: the range whole, which a call returns by value

#include "backgroundimage.hpp"
#include "mode.hpp"

namespace MWGui
{

    LoadingScreen::LoadingScreen(Resource::ResourceSystem* resourceSystem, MWRender::Renderer& renderer)
        : WindowBase("openmw_loading_screen.layout")
        , mResourceSystem(resourceSystem)
        , mRenderer(renderer)
        , mTargetFrameRate(120.0)
        , mLastWallpaperChangeTime(0.0)
        , mLastRenderTime(0.0)
        , mLoadingOnTime(0.0)
        , mImportantLabel(false)
        , mNestedLoadingCount(0)
        , mProgress(0)
        , mShowWallpaper(true)
    {
        getWidget(mLoadingText, "LoadingText");
        getWidget(mProgressBar, "ProgressBar");
        getWidget(mLoadingBox, "LoadingBox");
        getWidget(mNoteBox, "NoteBox");
        getWidget(mNoteText, "NoteText");
        getWidget(mSceneImage, "Scene");
        getWidget(mSplashImage, "Splash");

        mProgressBar->setScrollViewPage(1);
        constexpr std::size_t smallestRangeWithTrack = 2;
        mProgressBar->setScrollRange(smallestRangeWithTrack);

        findSplashScreens();

        findTextBoxParts(mMainWidget);
        if (!mLoadingText->isUserString("LoadingParts"))
            mTextBoxParts.push_back({ mLoadingText, { TextPart::Stage, TextPart::Label, TextPart::Item } });
    }

    LoadingScreen::~LoadingScreen() {}

    void LoadingScreen::findSplashScreens()
    {
        auto isSupportedExtension = [](const std::string_view& ext) {
            static const std::array<std::string, 7> supportedExtensions{ { "tga", "dds", "ktx", "png", "bmp", "jpeg",
                "jpg" } };
            return !ext.empty()
                && std::find(supportedExtensions.begin(), supportedExtensions.end(), ext) != supportedExtensions.end();
        };

        constexpr VFS::Path::NormalizedView splash("splash/");
        for (const auto& name : mResourceSystem->getVFS()->getRecursiveDirectoryIterator(splash))
        {
            if (isSupportedExtension(Misc::getFileExtension(name)))
                mSplashScreens.push_back(name);
        }
        if (mSplashScreens.empty())
            Log(Debug::Warning) << "Warning: no splash screens found!";
    }

    void LoadingScreen::findTextBoxParts(MyGUI::Widget* widget)
    {
        MyGUI::EnumeratorWidgetPtr widgets = widget->getEnumerator();
        while (widgets.next())
        {
            MyGUI::Widget* current = widgets.current();
            findTextBoxParts(current);

            MyGUI::TextBox* textBox = current->castType<MyGUI::TextBox>(false);
            if (textBox == nullptr || !textBox->isUserString("LoadingParts"))
                continue;

            std::vector<std::string_view> names;
            Misc::StringUtils::split(textBox->getUserString("LoadingParts"), names);

            TextBoxParts& textBoxParts = mTextBoxParts.emplace_back(TextBoxParts{ textBox, {} });
            for (std::string_view name : names)
            {
                if (const std::optional<TextPart> part = parseTextPart(name))
                    textBoxParts.mParts.push_back(*part);
                else if (!name.empty())
                    Log(Debug::Warning) << "Unknown part '" << name << "' of the loading text";
            }
        }
    }

    std::optional<LoadingScreen::TextPart> LoadingScreen::parseTextPart(std::string_view name)
    {
        if (name == "Stage")
            return TextPart::Stage;
        if (name == "Label")
            return TextPart::Label;
        if (name == "Counter")
            return TextPart::Counter;
        if (name == "Item")
            return TextPart::Item;
        return std::nullopt;
    }

    void LoadingScreen::setLabel(std::string_view label, bool important)
    {
        mImportantLabel = important;
        mLabel = label;
        clearItems();

        updateText();
    }

    std::string LoadingScreen::getText(const std::vector<TextPart>& parts) const
    {
        std::string text;
        const auto append = [&](std::string_view partText) {
            if (partText.empty())
                return;
            if (!text.empty())
                text += ' ';
            text += partText;
        };

        for (TextPart part : parts)
        {
            switch (part)
            {
                case TextPart::Stage:
                    if (mStartedStages > 0)
                        append(mStages[mStartedStages - 1].mLabel);
                    break;
                case TextPart::Label:
                    append(mLabel);
                    break;
                case TextPart::Counter:
                    if (mItemCount > 0)
                        append(std::format("{}/{}", mStartedItems, mItemCount));
                    break;
                case TextPart::Item:
                    append(MyGUI::TextIterator::toTagsString(mItemName).asUTF8());
                    break;
            }
        }
        return text;
    }

    void LoadingScreen::updateText()
    {
        for (const TextBoxParts& textBoxParts : mTextBoxParts)
            textBoxParts.mTextBox->setCaptionWithReplacing(getText(textBoxParts.mParts));

        std::int32_t padding = mLoadingBox->getWidth() - mLoadingText->getWidth();
        MyGUI::IntSize size(mLoadingText->getTextSize().width + padding, mLoadingBox->getHeight());
        size.width = std::max(300, size.width);
        mLoadingBox->setSize(size);

        if (MWBase::Environment::get().getWindowManager()->getMessagesCount() > 0)
            mLoadingBox->setPosition(mMainWidget->getWidth() / 2 - mLoadingBox->getWidth() / 2,
                mMainWidget->getHeight() / 2 - mLoadingBox->getHeight() / 2);
        else
            mLoadingBox->setPosition(mMainWidget->getWidth() / 2 - mLoadingBox->getWidth() / 2,
                mMainWidget->getHeight() - mLoadingBox->getHeight() - 8);

        placeNote();
    }

    void LoadingScreen::setNote(std::string_view note)
    {
        mNote = note;
        placeNote();
    }

    void LoadingScreen::placeNote()
    {
        mNoteBox->setVisible(!mNote.empty());
        if (mNote.empty())
            return;

        // The layout's own margins, read before the box is resized, which stretches the text with it.
        const MyGUI::IntSize padding = mNoteBox->getSize() - mNoteText->getSize();
        constexpr std::int32_t widthMost = 600;
        constexpr std::int32_t gap = 8;
        const std::int32_t width = std::min(widthMost, mMainWidget->getWidth() - 2 * gap);

        // The text wraps at the width its box has when the caption is set, so the width comes first
        // and the height is read after.
        mNoteBox->setSize(width, mNoteBox->getHeight());
        mNoteText->setCaptionWithReplacing(mNote);
        const std::int32_t height = mNoteText->getTextSize().height + padding.height;
        mNoteBox->setCoord(
            mMainWidget->getWidth() / 2 - width / 2, mLoadingBox->getTop() - gap - height, width, height);
    }

    void LoadingScreen::clearItems()
    {
        mItemName.clear();
        setItems(0, Loading::ItemBar::PerItem);
    }

    void LoadingScreen::setVisible(bool visible)
    {
        WindowBase::setVisible(visible);
        mSplashImage->setVisible(visible);
        mSceneImage->setVisible(visible);
    }

    double LoadingScreen::getTargetFrameRate() const
    {
        double frameRateLimit = mRenderer.getFrameRateLimit();
        if (frameRateLimit > 0)
            return std::min(frameRateLimit, mTargetFrameRate);
        else
            return mTargetFrameRate;
    }

    void LoadingScreen::loadingOn()
    {
        // Early-out if already on
        if (mNestedLoadingCount++ > 0 && mMainWidget->getVisible())
            return;

        mLoadingOnTime = mTimer.time_m();

        mRenderer.beginLoading();

        setVisible(true);

        mShowWallpaper = MWBase::Environment::get().getStateManager()->getState() == MWBase::StateManager::State_NoGame;

        if (mShowWallpaper)
        {
            changeWallpaper();
        }

        MWBase::Environment::get().getWindowManager()->pushGuiMode(mShowWallpaper ? GM_LoadingWallpaper : GM_Loading);
    }

    void LoadingScreen::loadingOff()
    {
        if (--mNestedLoadingCount > 0)
            return;

        if (mLastRenderTime < mLoadingOnTime)
        {
            // the loading was so fast that we didn't show loading screen at all
            // we may still want to show the label if the caller requested it
            if (mImportantLabel)
            {
                MWBase::Environment::get().getWindowManager()->messageBox(mLabel);
                mImportantLabel = false;
            }
        }
        else
            mImportantLabel = false; // label was already shown on loading screen

        setVisible(false);
        setNote({});

        mRenderer.endLoading();

        MWBase::Environment::get().getWindowManager()->removeGuiMode(GM_Loading);
        MWBase::Environment::get().getWindowManager()->removeGuiMode(GM_LoadingWallpaper);

        setStages({});
    }

    void LoadingScreen::changeWallpaper()
    {
        if (!mSplashScreens.empty())
        {
            std::string const& randomSplash = mSplashScreens.at(Misc::Rng::rollDice(mSplashScreens.size()));

            // TODO: add option (filename pattern?) to use image aspect ratio instead of 4:3
            // we can't do this by default, because the Morrowind splash screens are 1024x1024, but should be displayed
            // as 4:3
            mSplashImage->setVisible(true);
            mSplashImage->setBackgroundImage(randomSplash, true, Settings::gui().mStretchMenuBackground);
        }
        mSceneImage->setBackgroundImage({});
        mSceneImage->setVisible(false);
    }

    void LoadingScreen::setProgressRange(std::size_t range)
    {
        mProgressRange = range;
        mProgress = 0;
        updateProgressBar();
    }

    void LoadingScreen::setProgress(std::size_t value)
    {
        // skip expensive update if there isn't enough visible progress
        if (mProgressBar->getWidth() <= 0
            || value - mProgress < (mProgressRange + 1) / static_cast<std::size_t>(mProgressBar->getWidth()))
            return;
        value = std::min(value, mProgressRange);
        mProgress = value;
        updateProgressBar();
        draw();
    }

    void LoadingScreen::increaseProgress(std::size_t increase)
    {
        std::size_t value = mProgress + increase;
        value = std::min(value, mProgressRange);
        mProgress = value;
        updateProgressBar();
        draw();
    }

    float LoadingScreen::getBarFill() const
    {
        float fill = static_cast<float>(mProgress) / static_cast<float>(mProgressRange + 1);

        if (mItemBar == Loading::ItemBar::Shared && mStartedItems > 0 && mItemCount > 0)
        {
            const std::size_t itemIndex = std::min(mStartedItems, mItemCount) - 1;
            fill = (static_cast<float>(itemIndex) + fill) / static_cast<float>(mItemCount);
        }

        if (mStartedStages == 0)
            return fill;

        const auto addWeight = [](float weight, const Loading::Stage& stage) { return weight + stage.mWeight; };
        const auto currentStage = mStages.begin() + static_cast<std::ptrdiff_t>(mStartedStages - 1);
        const float finishedWeight = std::accumulate(mStages.begin(), currentStage, 0.f, addWeight);
        const float totalWeight = std::accumulate(mStages.begin(), mStages.end(), 0.f, addWeight);
        if (totalWeight <= 0.f)
            return fill;

        return (finishedWeight + currentStage->mWeight * fill) / totalWeight;
    }

    void LoadingScreen::updateProgressBar()
    {
        const std::int32_t lineSize = mProgressBar->getLineSize();
        const std::int32_t largestVisibleTrack = lineSize - 1;
        mProgressBar->setScrollPosition(0);
        mProgressBar->setTrackSize(
            std::min(static_cast<std::int32_t>(getBarFill() * static_cast<float>(lineSize)), largestVisibleTrack));
    }

    void LoadingScreen::setStages(const std::vector<Loading::Stage>& stages)
    {
        if (mNestedLoadingCount > 1)
            return;

        mStages = stages;
        mStartedStages = 0;
        clearItems();
    }

    void LoadingScreen::startStage()
    {
        if (mNestedLoadingCount > 1 || mStartedStages == mStages.size())
            return;

        ++mStartedStages;
        setLabel({}, false);
        setProgressRange(0);
    }

    void LoadingScreen::setItems(std::size_t count, Loading::ItemBar bar)
    {
        mItemCount = count;
        mItemBar = bar;
        mStartedItems = 0;
    }

    void LoadingScreen::startItem(std::string_view name, std::size_t range)
    {
        mItemName = name;
        ++mStartedItems;

        updateText();
        setProgressRange(range);
        draw();
    }

    bool LoadingScreen::needToDrawLoadingScreen()
    {
        if (mTimer.time_m() <= mLastRenderTime + (1.0 / getTargetFrameRate()) * 1000.0)
            return false;

        // the minimal delay before a loading screen shows
        constexpr float initialDelay = 0.05f;

        bool alreadyShown = (mLastRenderTime > mLoadingOnTime);
        double diff = (mTimer.time_m() - mLoadingOnTime);

        if (!alreadyShown)
        {
            // bump the delay by the current progress - i.e. if during the initial delay the loading
            // has almost finished, no point showing the loading screen now
            diff -= static_cast<double>(getBarFill() * 100.f);
        }

        if (!mShowWallpaper && diff < static_cast<double>(initialDelay * 1000))
            return false;
        return true;
    }

    void LoadingScreen::showFrozenFrame()
    {
        // Copy the current framebuffer onto a texture and display that texture as the background image
        // Note, we could also set the camera to disable clearing and have the background image transparent,
        // but then we get shaking effects on buffer swaps.

        mSplashImage->setBackgroundImage({});
        mSplashImage->setVisible(false);

        mSceneImage->setRenderItemTexture(&mRenderer.freezeFrame());
        // The widget is Y-down, the frozen frame is Y-up, so this UV is inverted
        mSceneImage->getSubWidgetMain()->_setUVSet(MyGUI::FloatRect(0.f, 1.f, 1.f, 0.f));
        mSceneImage->setVisible(true);
    }

    void LoadingScreen::copyNextFrame()
    {
        // Upstream arms a copy of the window here, which may hold any of its previous frames. The renderer's
        // frozen frame is read from what it drew last when the screen comes up, so the screenshot frame a save
        // draws right before its loading screen is already the one shown, and there is nothing to arm.
    }

    void LoadingScreen::draw()
    {
        if (!needToDrawLoadingScreen())
            return;

        if (mShowWallpaper && mTimer.time_m() > mLastWallpaperChangeTime + 5000 * 1)
        {
            mLastWallpaperChangeTime = mTimer.time_m();
            changeWallpaper();
        }

        if (!mShowWallpaper && mLastRenderTime < mLoadingOnTime)
        {
            showFrozenFrame();
        }

        MWBase::Environment::get().getInputManager()->update(0, true, true);

        osg::Stats* const stats = &mRenderer.getStats();
        const std::uint32_t frameNumber = mRenderer.getFrameStamp().getFrameNumber();

        stats->setAttribute(frameNumber, "Loading", 1);

        mResourceSystem->reportStats(frameNumber, stats);

        mRenderer.renderLoadingFrame(getTargetFrameRate());
        mLastRenderTime = mTimer.time_m();
    }

}
