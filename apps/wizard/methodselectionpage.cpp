#include "methodselectionpage.hpp"

#include <cstdint>

#include <QDesktopServices>
#include <QUrl>

#include <components/qtutil/scalableicon.hpp>

#include "installsfromdisc.hpp"
#include "mainwizard.hpp"

Wizard::MethodSelectionPage::MethodSelectionPage(QWidget* parent)
    : QWizardPage(parent) {
    mWizard = qobject_cast<MainWizard*>(parent);

    setupUi(this);

    installerIcon->setIcon(QtUtil::ScalableIcon::load(":system-installer"));
    folderIcon->setIcon(QtUtil::ScalableIcon::load(":folder"));
    buyLinkButton->setIcon(QtUtil::ScalableIcon::load(":dollar"));

    if constexpr (!sInstallsFromDisc) {
        retailDiscRadioButton->setEnabled(false);
        existingLocationRadioButton->setChecked(true);
    }

    QFont font = existingLocationRadioButton->font();
    font.setBold(true);
    existingLocationRadioButton->setFont(font);
    retailDiscRadioButton->setFont(font);

    registerField(QStringLiteral("installation.retailDisc"), retailDiscRadioButton);

    connect(buyLinkButton, &QPushButton::released, this, &MethodSelectionPage::handleBuyButton);
}

std::int32_t Wizard::MethodSelectionPage::nextId() const {
    if (field(QStringLiteral("installation.retailDisc")).toBool()) {
        return MainWizard::Page_InstallationTarget;
    }

    return MainWizard::Page_ExistingInstallation;
}

void Wizard::MethodSelectionPage::handleBuyButton() {
    QDesktopServices::openUrl(QUrl("https://openmw.org/faq/#do_i_need_morrowind"));
}
