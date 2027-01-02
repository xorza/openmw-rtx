#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>

#include <components/threads/thread.hpp>

#include "savegamedialog.hpp"
#include "windowbase.hpp"

namespace Threads {
class ThreadSystem;
}

namespace Gui {
class ImageButton;
}

namespace VFS {
class Manager;
}

namespace MWGui {

class BackgroundImage;
class VideoWidget;

class MenuVideo {
    MyGUI::ImageBox* mVideoBackground;
    VideoWidget* mVideo;
    Threads::Thread mThread;

    void run(const std::stop_token& stop);

public:
    MenuVideo(Threads::ThreadSystem& threads, const VFS::Manager* vfs);
    void resize(std::int32_t screenWidth, std::int32_t screenHeight);
    void commitFrame();
    ~MenuVideo();
};

class MainMenu : public WindowBase {
    std::int32_t mWidth;
    std::int32_t mHeight;

    bool mHasAnimatedMenu;

public:
    MainMenu(
        Threads::ThreadSystem& threads,
        std::int32_t w,
        std::int32_t h,
        const VFS::Manager* vfs,
        const std::string& versionDescription
    );

    void onResChange(std::int32_t w, std::int32_t h) override;
    bool onControllerButtonEvent(const SDL_GamepadButtonEvent& arg) override;

    void setVisible(bool visible) override;

    void onFrame(float) override;

    bool exit() override;

private:
    Threads::ThreadSystem& mThreads;
    const VFS::Manager* mVFS;

    MyGUI::Widget* mButtonBox = nullptr;
    MyGUI::TextBox* mVersionText{};

    BackgroundImage* mBackground = nullptr;

    std::optional<MenuVideo> mVideo; // For animated main menus

    std::map<std::string, Gui::ImageButton*, std::less<>> mButtons;

    void onButtonClicked(MyGUI::Widget* sender);
    void onNewGameConfirmed();
    void onExitConfirmed();

    void showBackground(bool show);

    void updateMenu();

    std::unique_ptr<SaveGameDialog> mSaveGameDialog;
};

} // namespace MWGui
