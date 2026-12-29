#include "scenetoolbar.hpp"

#include <cstdint>

#include <QVBoxLayout>

#include <apps/opencs/model/prefs/shortcut.hpp>

#include "scenetool.hpp"

void CSVWidget::SceneToolbar::focusInEvent(QFocusEvent* event) {
    QWidget::focusInEvent(event);

    if (mLayout->count()) {
        dynamic_cast<QWidgetItem&>(*mLayout->itemAt(0)).widget()->setFocus();
    }
}

CSVWidget::SceneToolbar::SceneToolbar(std::int32_t buttonSize, QWidget* parent)
    : QWidget(parent)
    , mButtonSize(buttonSize)
    , mIconSize(buttonSize - 6) {
    setFixedWidth(mButtonSize);

    mLayout = new QVBoxLayout(this);
    mLayout->setAlignment(Qt::AlignTop);

    mLayout->setContentsMargins(QMargins(0, 0, 0, 0));

    setLayout(mLayout);

    auto* focusSceneShortcut = new CSMPrefs::Shortcut("scene-focus-toolbar", this);
    connect(focusSceneShortcut, qOverload<>(&CSMPrefs::Shortcut::activated), this, &SceneToolbar::focusSceneRequest);
}

void CSVWidget::SceneToolbar::addTool(SceneTool* tool, SceneTool* insertPoint) {
    if (!insertPoint) {
        mLayout->addWidget(tool, 0, Qt::AlignTop);
    } else {
        std::int32_t index = mLayout->indexOf(insertPoint);
        mLayout->insertWidget(index + 1, tool, 0, Qt::AlignTop);
    }
}

void CSVWidget::SceneToolbar::removeTool(SceneTool* tool) {
    mLayout->removeWidget(tool);
}

std::int32_t CSVWidget::SceneToolbar::getButtonSize() const {
    return mButtonSize;
}

std::int32_t CSVWidget::SceneToolbar::getIconSize() const {
    return mIconSize;
}
