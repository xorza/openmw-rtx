#include "windowbase.hpp"

#include <cstddef>
#include <cstdint>

#include <MyGUI_Button.h>
#include <MyGUI_InputManager.h>
#include <MyGUI_RenderManager.h>

#include <apps/openmw/mwbase/environment.hpp>
#include <apps/openmw/mwbase/windowmanager.hpp>
#include <components/widgets/imagebutton.hpp>

#include "draganddrop.hpp"
#include "exposedwindow.hpp"

using namespace MWGui;

std::size_t MWGui::wrap(std::size_t index, std::size_t max, std::int32_t delta) {
    if (max == 0) {
        return 0;
    }
    if (delta >= 0) {
        auto absDelta = static_cast<std::uint32_t>(delta);
        // Each branch states its own case, kept apart to be read and changed as its own.
        // NOLINTBEGIN(bugprone-branch-clone)
        if (absDelta >= max) {
            return 0;
        }
        if (index >= max - absDelta) {
            return 0;
        }
        // NOLINTEND(bugprone-branch-clone)
        return index + absDelta;
    }
    auto absDelta = static_cast<std::size_t>(-static_cast<std::ptrdiff_t>(delta));
    index = std::min(index, max);
    if (index >= absDelta) {
        return index - absDelta;
    }
    return max - 1;
}

void MWGui::setControllerFocus(const std::vector<MyGUI::Button*>& buttons, std::size_t index, bool focused) {
    if (index < buttons.size()) {
        buttons[index]->setStateSelected(focused);
    }
}

WindowBase::WindowBase(std::string_view parLayout)
    : Layout(parLayout) {
    mMainWidget->setVisible(false);

    auto* window = mMainWidget->castType<Window>(false);
    if (!window) {
        return;
    }

    MyGUI::Button* button = nullptr;
    MyGUI::VectorWidgetPtr widgets = window->getSkinWidgetsByName("Action");
    for (MyGUI::Widget* widget : widgets) {
        if (widget->isUserString("SupportDoubleClick")) {
            button = widget->castType<MyGUI::Button>();
        }
    }

    if (button) {
        button->eventMouseButtonDoubleClick += MyGUI::newDelegate(this, &WindowBase::onDoubleClick);
    }
}

void WindowBase::onTitleDoubleClicked() {
    if (MyGUI::InputManager::getInstance().isShiftPressed()) {
        MWBase::Environment::get().getWindowManager()->toggleMaximized(this);
    }
}

void WindowBase::onDoubleClick(MyGUI::Widget* /*sender*/) {
    onTitleDoubleClicked();
}

void WindowBase::setVisible(bool visible) {
    visible = visible && !mDisabledByLua;
    bool wasVisible = mMainWidget->getVisible();
    mMainWidget->setVisible(visible);

    if (visible) {
        onOpen();
    } else if (wasVisible) {
        onClose();
    }
}

bool WindowBase::isVisible() const {
    return mMainWidget->getVisible();
}

void WindowBase::center() {
    // Centre dialog

    MyGUI::IntSize layerSize = MyGUI::RenderManager::getInstance().getViewSize();
    if (mMainWidget->getLayer()) {
        layerSize = mMainWidget->getLayer()->getSize();
    }

    MyGUI::IntCoord coord = mMainWidget->getCoord();
    coord.left = (layerSize.width - coord.width) / 2;
    coord.top = (layerSize.height - coord.height) / 2;
    mMainWidget->setCoord(coord);
}

void WindowBase::clampWindowCoordinates(MyGUI::Window* window) {
    MyGUI::IntSize viewSize = MyGUI::RenderManager::getInstance().getViewSize();
    if (window->getLayer()) {
        viewSize = window->getLayer()->getSize();
    }

    // Window's minimum size is larger than the screen size, can not clamp coordinates
    auto minSize = window->getMinSize();
    if (minSize.width > viewSize.width || minSize.height > viewSize.height) {
        return;
    }

    std::int32_t left = std::max(0, window->getPosition().left);
    std::int32_t top = std::max(0, window->getPosition().top);
    std::int32_t width = std::clamp(window->getSize().width, 0, viewSize.width);
    std::int32_t height = std::clamp(window->getSize().height, 0, viewSize.height);
    if (left + width > viewSize.width) {
        left = viewSize.width - width;
    }

    if (top + height > viewSize.height) {
        top = viewSize.height - height;
    }

    if (window->getSize().width != width || window->getSize().height != height) {
        window->setSize(width, height);
    }

    if (window->getPosition().left != left || window->getPosition().top != top) {
        window->setPosition(left, top);
    }
}

WindowModal::WindowModal(const std::string& parLayout)
    : WindowBase(parLayout) {}

void WindowModal::onOpen() {
    MWBase::Environment::get().getWindowManager()->addCurrentModal(this); // Set so we can escape it if needed

    MyGUI::Widget* focus = MyGUI::InputManager::getInstance().getKeyFocusWidget();
    MyGUI::InputManager::getInstance().addWidgetModal(mMainWidget);
    MyGUI::InputManager::getInstance().setKeyFocusWidget(focus);
}

void WindowModal::onClose() {
    MWBase::Environment::get().getWindowManager()->removeCurrentModal(this);
    MWBase::Environment::get().getWindowManager()->updateControllerButtonsOverlay();

    MyGUI::InputManager::getInstance().removeWidgetModal(mMainWidget);
}

NoDrop::NoDrop(DragAndDrop* drag, MyGUI::Widget* widget)
    : mWidget(widget)
    , mDrag(drag)
    , mTransparent(false) {}

void NoDrop::onFrame(float dt) {
    if (!mWidget) {
        return;
    }

    MyGUI::IntPoint mousePos = MyGUI::InputManager::getInstance().getMousePosition();

    if (mDrag->mIsOnDragAndDrop) {
        MyGUI::Widget* focus = MyGUI::InputManager::getInstance().getMouseFocusWidget();
        while (focus && focus != mWidget) {
            focus = focus->getParent();
        }

        if (focus == mWidget) {
            mTransparent = true;
        }
    }
    if (!mWidget->getAbsoluteCoord().inside(mousePos)) {
        mTransparent = false;
    }

    if (mTransparent) {
        mWidget->setNeedMouseFocus(false); // Allow click-through
        setAlpha(std::max(0.13f, mWidget->getAlpha() - dt * 5));
    } else {
        mWidget->setNeedMouseFocus(true);
        setAlpha(std::min(1.0f, mWidget->getAlpha() + dt * 5));
    }
}

void NoDrop::setAlpha(float alpha) {
    if (mWidget) {
        mWidget->setAlpha(alpha);
    }
}

BookWindowBase::BookWindowBase(std::string_view parLayout)
    : WindowBase(parLayout) {}

float BookWindowBase::adjustButton(std::string_view name) {
    Gui::ImageButton* button = nullptr;
    WindowBase::getWidget(button, name);
    MyGUI::IntSize requested = button->getRequestedSize();
    float scale = static_cast<float>(requested.height) / static_cast<float>(button->getSize().height);
    MyGUI::IntSize newSize(
        static_cast<std::int32_t>(static_cast<float>(requested.width) / scale),
        static_cast<std::int32_t>(static_cast<float>(requested.height) / scale)
    );
    button->setSize(newSize);

    if (button->getAlign().isRight()) {
        MyGUI::IntSize diff = (button->getSize() - requested);
        diff.width = static_cast<std::int32_t>(static_cast<float>(diff.width) / scale);
        diff.height = static_cast<std::int32_t>(static_cast<float>(diff.height) / scale);
        button->setPosition(button->getPosition() + MyGUI::IntPoint(diff.width, 0));
    }

    return scale;
}
