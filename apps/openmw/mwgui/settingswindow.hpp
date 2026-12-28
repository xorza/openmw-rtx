#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include <components/files/configurationmanager.hpp>
#include <components/lua_ui/adapter.hpp>
#include <components/rtx/options/upscale.hpp>

#include "windowbase.hpp"

namespace MWRender
{
    class Renderer;
}

namespace MWGui
{
    class SettingsWindow : public WindowBase
    {
    public:
        /// @param renderer asked what it offers the player, and outlives the window.
        SettingsWindow(Files::ConfigurationManager& cfgMgr, const MWRender::Renderer& renderer);

        void onOpen() override;

        void onClose() override;

        void onFrame(float duration) override;

        void updateControlsBox();

        void updateVSyncModeSettings();
        void updateRayTracingSettings();
        void updateUpscaleList();
        void updateBounceRaysSlider();
        void updateHdrButton();

        void updateWindowModeSettings();

        void onResChange(std::int32_t, std::int32_t) override;

        void refitText() override { layoutControlsBox(); }

        bool onControllerButtonEvent(const SDL_GamepadButtonEvent& arg) override;

    protected:
        MyGUI::TabControl* mSettingsTab{};
        MyGUI::Button* mOkButton{};

        // graphics
        MyGUI::ListBox* mResolutionList{};
        MyGUI::ComboBox* mWindowModeList{};
        MyGUI::ComboBox* mVSyncModeList{};
        MyGUI::Button* mWindowBorderButton{};
        MyGUI::Button* mHdrButton{};
        MyGUI::Widget* mHdrText{};
        MyGUI::ComboBox* mAnisotropy{};

        MyGUI::ComboBox* mPrimaryLanguage{};
        MyGUI::ComboBox* mSecondaryLanguage{};
        MyGUI::Button* mGmstOverridesL10n{};

        MyGUI::ComboBox* mRayTracingUpscale{};
        MyGUI::ComboBox* mRayTracingUpscaler{};
        MyGUI::ScrollBar* mRayTracingBounceRays{};
        const MWRender::Renderer& mRenderer;
        std::span<const Rtx::UpscalerChoice> mUpscalers;

        /// `MWRender::Renderer::offersHdr` as the box last showed it.
        bool mHdrOffered = false;

        // controls
        MyGUI::ScrollView* mControlsBox{};
        MyGUI::Button* mResetControlsButton{};
        MyGUI::Button* mKeyboardSwitch{};
        MyGUI::Button* mControllerSwitch{};
        bool mKeyboardMode; // if true, setting up the keyboard. Otherwise, it's controller

        MyGUI::EditBox* mScriptFilter{};
        MyGUI::ListBox* mScriptList{};
        MyGUI::Widget* mScriptBox{};
        MyGUI::Widget* mScriptDisabled{};
        MyGUI::ScrollView* mScriptView{};
        LuaUi::LuaAdapter* mScriptAdapter{};
        std::size_t mCurrentPage;

        void onTabChanged(MyGUI::TabControl* sender, std::size_t index);
        void onOkButtonClicked(MyGUI::Widget* sender);
        void onAnisotropyChanged(MyGUI::ComboBox* sender, std::size_t pos);
        void onSliderChangePosition(MyGUI::ScrollBar* scroller, std::size_t pos);
        void onSliderSettled(MyGUI::ScrollBar* scroller, std::size_t pos);

        /// Shows the value a slider's position stands for on its label, and `write`s it to its
        /// setting.
        void takeSliderPosition(MyGUI::ScrollBar* scroller, std::size_t pos, bool write);
        void onButtonToggled(MyGUI::Widget* sender);
        void onResolutionSelected(MyGUI::ListBox* sender, std::size_t index);
        void onResolutionAccept();
        void onResolutionCancel();
        void highlightCurrentResolution();

        void onPrimaryLanguageChanged(MyGUI::ComboBox* sender, std::size_t pos) { onLanguageChanged(0, sender, pos); }
        void onSecondaryLanguageChanged(MyGUI::ComboBox* sender, std::size_t pos) { onLanguageChanged(1, sender, pos); }
        void onLanguageChanged(std::size_t langPriority, MyGUI::ComboBox* sender, std::size_t pos);
        void onGmstOverridesL10nChanged(MyGUI::Widget* sender);

        void onWindowModeChanged(MyGUI::ComboBox* sender, std::size_t pos);
        void onVSyncModeChanged(MyGUI::ComboBox* sender, std::size_t pos);
        void onRayTracingUpscaleChanged(MyGUI::ComboBox* sender, std::size_t pos);
        void onRayTracingUpscalerChanged(MyGUI::ComboBox* sender, std::size_t pos);

        void onRebindAction(MyGUI::Widget* sender);
        void onInputTabMouseWheel(MyGUI::Widget* sender, std::int32_t rel);
        void onResetDefaultBindings(MyGUI::Widget* sender);
        void onResetDefaultBindingsAccept();
        void onKeyboardSwitchClicked(MyGUI::Widget* sender);
        void onControllerSwitchClicked(MyGUI::Widget* sender);

        void onWindowResize(MyGUI::Window* sender);

        void onScriptFilterChange(MyGUI::EditBox*);
        void onScriptListSelection(MyGUI::ListBox*, std::size_t index);

        void apply();

        void configureWidgets(MyGUI::Widget* widget, bool init);
        MyGUI::TextBox* getSliderLabel(MyGUI::ScrollBar* scroller) const;

        void layoutControlsBox();
        void renderScriptSettings();

        void computeMinimumWindowSize();

    private:
        void resetScrollbars();
        Files::ConfigurationManager& mCfgMgr;
    };
}
