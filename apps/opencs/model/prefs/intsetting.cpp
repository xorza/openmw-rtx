
#include "intsetting.hpp"

#include <cstdint>
#include <limits>

#include <QLabel>
#include <QMutexLocker>
#include <QSpinBox>

#include "category.hpp"
#include "setting.hpp"
#include "state.hpp"

CSMPrefs::IntSetting::IntSetting(
    Category* parent,
    QMutex* mutex,
    std::string_view key,
    const QString& label,
    Settings::Index& index
)
    : TypedSetting(parent, mutex, key, label, index)
    , mMin(0)
    , mMax(std::numeric_limits<std::int32_t>::max())
    , mWidget(nullptr) {}

CSMPrefs::IntSetting& CSMPrefs::IntSetting::setRange(std::int32_t min, std::int32_t max) {
    mMin = min;
    mMax = max;
    return *this;
}

CSMPrefs::IntSetting& CSMPrefs::IntSetting::setMin(std::int32_t min) {
    mMin = min;
    return *this;
}

CSMPrefs::IntSetting& CSMPrefs::IntSetting::setMax(std::int32_t max) {
    mMax = max;
    return *this;
}

CSMPrefs::IntSetting& CSMPrefs::IntSetting::setTooltip(const std::string& tooltip) {
    mTooltip = tooltip;
    return *this;
}

CSMPrefs::SettingWidgets CSMPrefs::IntSetting::makeWidgets(QWidget* parent) {
    auto* label = new QLabel(getLabel(), parent);

    mWidget = new QSpinBox(parent);
    mWidget->setRange(mMin, mMax);
    mWidget->setValue(getValue());

    if (!mTooltip.empty()) {
        QString tooltip = QString::fromUtf8(mTooltip.c_str());
        label->setToolTip(tooltip);
        mWidget->setToolTip(tooltip);
    }

    connect(mWidget, qOverload<std::int32_t>(&QSpinBox::valueChanged), this, &IntSetting::valueChanged);

    return SettingWidgets{ .mLabel = label, .mInput = mWidget };
}

void CSMPrefs::IntSetting::updateWidget() {
    if (mWidget) {
        mWidget->setValue(getValue());
    }
}

void CSMPrefs::IntSetting::valueChanged(std::int32_t value) {
    setValue(value);
    getParent()->getState()->update(*this);
}
