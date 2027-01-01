#include "graphicspage.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

#include <QCheckBox>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPalette>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QScreen>
#include <QStandardItemModel>
#include <QtGlobal>
#include <SDL3/SDL_video.h>

#include <components/common/containers/menu.hpp>
#include <components/dlss/dlss.hpp>
#include <components/framing/display.hpp>
#include <components/framing/presentation.hpp>
#include <components/platform/gpu.hpp>
#include <components/qtutil/filepath.hpp>
#include <components/sdlutil/sdldisplay.hpp>
#include <components/settings/values.hpp>
#include <components/upscaling/upscaling.hpp>

#include "sdlinit.hpp"

namespace {
QString textOf(const std::string_view value) {
    return QString::fromUtf8(value.data(), static_cast<std::int32_t>(value.size()));
}

// In the context the .ui's own strings are translated in, which is where these came from
constexpr std::array<MenuLabel<Upscaling::Upscale>, Upscaling::sUpscaleMenu.size()> sUpscaleLabels{ {
    { Upscaling::Upscale::UltraPerformance, QT_TRANSLATE_NOOP("GraphicsPage", "Ultra Performance") },
    { Upscaling::Upscale::Performance, QT_TRANSLATE_NOOP("GraphicsPage", "Performance") },
    { Upscaling::Upscale::Balanced, QT_TRANSLATE_NOOP("GraphicsPage", "Balanced") },
    { Upscaling::Upscale::Quality, QT_TRANSLATE_NOOP("GraphicsPage", "Quality") },
    { Upscaling::Upscale::Native, QT_TRANSLATE_NOOP("GraphicsPage", "Native") },
} };
static_assert(Common::followsMenu(sUpscaleLabels, Upscaling::sUpscaleMenu));

constexpr std::array<MenuLabel<Upscaling::UpscalerChoice>, Upscaling::sUpscalerMenu.size()> sUpscalerLabels{ {
    { Upscaling::UpscalerChoice::Off, QT_TRANSLATE_NOOP("GraphicsPage", "Off") },
    { Upscaling::UpscalerChoice::Fsr, QT_TRANSLATE_NOOP("GraphicsPage", "AMD FSR 3.1") },
    { Upscaling::UpscalerChoice::Dlss, QT_TRANSLATE_NOOP("GraphicsPage", "NVIDIA DLSS") },
} };
static_assert(Common::followsMenu(sUpscalerLabels, Upscaling::sUpscalerMenu));

template <class Enum>
void addMenuItems(QComboBox* box, std::span<const MenuLabel<Enum>> labels) {
    for (const MenuLabel<Enum>& label : labels) {
        box->addItem(QCoreApplication::translate("GraphicsPage", label.mLabel));
    }
}
} // namespace

Launcher::GraphicsPage::GraphicsPage(Disk::FileSystem& disk, DlssLibrary::Folders dlss, QWidget* parent)
    : QWidget(parent)
    , mDisk(disk)
    , mDlssFolders(std::move(dlss)) {
    setObjectName("GraphicsPage");
    setupUi(this);

    // Set the maximum res we can set in windowed mode
    QRect res = getMaximumResolution();
    customWidthSpinBox->setMaximum(res.width());
    customHeightSpinBox->setMaximum(res.height());

    mNetwork = new QNetworkAccessManager(this);

    addMenuItems<Upscaling::Upscale>(rayTracingUpscaleComboBox, sUpscaleLabels);
    buildUpscalerItems();
    connect(
        rayTracingUpscalerComboBox, qOverload<std::int32_t>(&QComboBox::currentIndexChanged), this,
        &GraphicsPage::slotUpscalerChanged
    );
    rayTracingDistantLandSpinBox->setRange(
        static_cast<std::int32_t>(Settings::RTXCategory::sMinDistantLandCellsInMenu),
        static_cast<std::int32_t>(Settings::RTXCategory::sMaxDistantLandCells)
    );

    connect(
        windowModeComboBox, qOverload<std::int32_t>(&QComboBox::currentIndexChanged), this,
        &GraphicsPage::slotFullScreenChanged
    );
    connect(standardRadioButton, &QRadioButton::toggled, this, &GraphicsPage::slotStandardToggled);
    connect(
        screenComboBox, qOverload<std::int32_t>(&QComboBox::currentIndexChanged), this, &GraphicsPage::screenChanged
    );
    connect(framerateLimitCheckBox, &QCheckBox::toggled, this, &GraphicsPage::slotFramerateLimitToggled);
    connect(downloadDlssButton, &QPushButton::clicked, this, &GraphicsPage::downloadDlss);
    // A note on the setting above it, in the muted ink a secondary line takes, one line with its action beside it.
    dlssStatusLabel->setForegroundRole(QPalette::PlaceholderText);
}

/// What one download of the DLSS library holds while it runs: the bytes go into the file and the
/// hash as they arrive, so memory holds a chunk and not the library, and the file is committed only
/// once the size and the checksum match NVIDIA's pinned release.
struct Launcher::GraphicsPage::DlssDownload {
    /// Who ended the download, written by whoever of ours does: `Reply` while none has, where the reply ended by
    /// itself, finished, failed or timed out. `Cancelled` is the player's and the one silent end.
    enum class Ended : std::uint8_t {
        Reply,
        Cancelled,
        TooLarge,
        NotWritten,
    };

    DlssDownload(const DlssLibrary::Download& feature, const QString& target)
        : mFeature(feature)
        , mFile(target) {}

    /// Takes what the reply has received into the file and the hash, and aborts the reply where it
    /// passes the pinned size or the file refuses it.
    void take() {
        const QByteArray chunk = mReply->readAll();
        mReceived += static_cast<std::uint64_t>(chunk.size());

        if (mReceived > mFeature.mBytes) {
            end(Ended::TooLarge);
        } else if (mFile.write(chunk) != chunk.size()) {
            end(Ended::NotWritten);
        } else {
            mHash.addData(chunk);
        }
    }

    /// Ends the download for `why`, which is ours and not the reply's. Aborting ends the reply, whose `finished` may
    /// let go of this before `abort` returns: nothing of this is read after it.
    void end(const Ended why) {
        mEnded = why;
        mReply->abort();
    }

    DlssLibrary::Download mFeature;
    QSaveFile mFile;
    QCryptographicHash mHash{ QCryptographicHash::Sha256 };
    std::uint64_t mReceived = 0;
    Ended mEnded = Ended::Reply;

    /// Owned by the page's network manager and the page, and let go of with `deleteLater` once the
    /// download ends, since either may be the sender of the signal that ends it.
    QNetworkReply* mReply = nullptr;
    QProgressDialog* mProgress = nullptr;
};

Launcher::GraphicsPage::~GraphicsPage() = default;

void Launcher::GraphicsPage::buildUpscalerItems() {
    mUpscalers = Upscaling::offeredUpscalers(Platform::Gpu::has(Platform::Gpu::Vendor::Nvidia));
    addMenuItems<Upscaling::UpscalerChoice>(
        rayTracingUpscalerComboBox, std::span(sUpscalerLabels).first(mUpscalers.size())
    );
    refreshDlssState();
}

void Launcher::GraphicsPage::refreshDlssState() {
    mDlssInstalled = DlssLibrary::installedIn(mDisk, mDlssFolders);

    if (std::ranges::find(mUpscalers, Upscaling::UpscalerChoice::Dlss) == mUpscalers.end()) {
        downloadDlssButton->hide();
        dlssStatusLabel->hide();
        return;
    }

    setDlssItemEnabled(mDlssInstalled);
    downloadDlssButton->setVisible(!mDlssInstalled);
    dlssStatusLabel->setVisible(true);
    dlssStatusLabel->setText(
        mDlssInstalled ? tr("DLSS is installed.")
                       : tr("DLSS is not installed. <a href=\"%1\">NVIDIA's licence</a> applies.")
                             .arg(textOf(DlssLibrary::sLicenseUrl))
    );
}

void Launcher::GraphicsPage::setDlssItemEnabled(const bool enabled) {
    const auto found = std::ranges::find(mUpscalers, Upscaling::UpscalerChoice::Dlss);
    if (found == mUpscalers.end()) {
        return;
    }

    if (auto* model = qobject_cast<QStandardItemModel*>(rayTracingUpscalerComboBox->model())) {
        if (QStandardItem* item = model->item(static_cast<std::int32_t>(std::distance(mUpscalers.begin(), found)));
            item != nullptr) {
            item->setEnabled(enabled);
        }
    }
}

void Launcher::GraphicsPage::downloadDlss() {
    if (mDlssInstalled || mDlssDownload != nullptr) {
        return;
    }

    const std::filesystem::path& directory = mDlssFolders.mRuntime;
    if (directory.empty()) {
        QMessageBox::critical(this, tr("Download DLSS"), tr("Could not find a folder for DLSS."));
        return;
    }

    std::error_code errorCode;
    std::filesystem::create_directories(directory, errorCode);
    if (errorCode) {
        QMessageBox::critical(
            this, tr("Download DLSS"),
            tr("Could not create the DLSS folder: %1").arg(QString::fromStdString(errorCode.message()))
        );
        return;
    }

    const DlssLibrary::Download feature = DlssLibrary::download();
    auto download = std::make_unique<DlssDownload>(feature, QtUtil::pathToQString(directory / feature.mFileName));
    if (!download->mFile.open(QIODevice::WriteOnly)) {
        QMessageBox::critical(
            this, tr("Download DLSS"), tr("Could not save DLSS: %1").arg(download->mFile.errorString())
        );
        return;
    }

    QNetworkRequest request(QUrl(textOf(feature.mUrl)));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60000);
    download->mReply = mNetwork->get(request);

    download->mProgress = new QProgressDialog(tr("Downloading DLSS..."), tr("Cancel"), 0, 100, this);
    download->mProgress->setWindowModality(Qt::WindowModal);
    download->mProgress->setAutoReset(false);

    QProgressDialog* const progress = download->mProgress;
    const std::uint64_t pinned = feature.mBytes;
    connect(download->mReply, &QNetworkReply::downloadProgress, progress, [progress, pinned](const qint64 received) {
        progress->setValue(
            static_cast<std::int32_t>(
                std::min<std::uint64_t>(static_cast<std::uint64_t>(received), pinned) * 100 / pinned
            )
        );
    });
    // Qt ends a transfer it timed out through the same `abort` and the same error a caller's does, so the page says
    // which end was the player's.
    connect(progress, &QProgressDialog::canceled, this, [this, cancelled = download.get()] {
        if (mDlssDownload.get() == cancelled) {
            cancelled->end(DlssDownload::Ended::Cancelled);
        }
    });
    connect(download->mReply, &QNetworkReply::readyRead, this, &GraphicsPage::readDlssDownload);
    connect(download->mReply, &QNetworkReply::finished, this, &GraphicsPage::finishDlssDownload);

    downloadDlssButton->setEnabled(false);
    mDlssDownload = std::move(download);
    progress->open();
}

void Launcher::GraphicsPage::readDlssDownload() {
    if (mDlssDownload != nullptr && mDlssDownload->mEnded == DlssDownload::Ended::Reply) {
        mDlssDownload->take();
    }
}

void Launcher::GraphicsPage::finishDlssDownload() {
    if (mDlssDownload == nullptr) {
        return;
    }

    // The last bytes, which may come with the end and no `readyRead` of their own.
    if (mDlssDownload->mEnded == DlssDownload::Ended::Reply
        && mDlssDownload->mReply->error() == QNetworkReply::NoError) {
        mDlssDownload->take();
    }

    const std::unique_ptr<DlssDownload> download = std::move(mDlssDownload);
    download->mReply->deleteLater();
    // Hidden and not closed: a progress dialog that closes says it was cancelled.
    download->mProgress->hide();
    download->mProgress->deleteLater();
    downloadDlssButton->setEnabled(true);

    const QString title = tr("Download DLSS");
    switch (download->mEnded) {
        case DlssDownload::Ended::Cancelled:
            return;
        case DlssDownload::Ended::TooLarge:
            QMessageBox::critical(this, title, tr("The downloaded file is larger than expected."));
            return;
        case DlssDownload::Ended::NotWritten:
            QMessageBox::critical(this, title, tr("Could not save DLSS: %1").arg(download->mFile.errorString()));
            return;
        case DlssDownload::Ended::Reply:
            break;
    }

    if (download->mReply->error() != QNetworkReply::NoError) {
        QMessageBox::critical(this, title, tr("The download failed: %1").arg(download->mReply->errorString()));
        return;
    }

    const std::string_view sha256 = download->mFeature.mSha256;
    if (download->mReceived != download->mFeature.mBytes
        || download->mHash.result().toHex() != QByteArray(sha256.data(), static_cast<qsizetype>(sha256.size()))) {
        QMessageBox::critical(this, title, tr("The downloaded file has the wrong checksum."));
        return;
    }

    if (!download->mFile.commit()) {
        QMessageBox::critical(this, title, tr("Could not save DLSS: %1").arg(download->mFile.errorString()));
        return;
    }

    mDlssInstalled = true;
    setDlssItemEnabled(true);
    downloadDlssButton->hide();
    dlssStatusLabel->setText(tr("DLSS is installed."));

    const auto found = std::ranges::find(mUpscalers, Upscaling::UpscalerChoice::Dlss);
    if (found != mUpscalers.end()) {
        rayTracingUpscalerComboBox->setCurrentIndex(
            static_cast<std::int32_t>(std::distance(mUpscalers.begin(), found))
        );
    }
}

bool Launcher::GraphicsPage::setupSDL() {
    bool sdlConnectSuccessful = initSDL();
    if (!sdlConnectSuccessful) {
        return false;
    }

    std::int32_t displays = 0;
    SDL_free(SDL_GetDisplays(&displays));

    if (displays == 0) {
        QMessageBox msgBox;
        msgBox.setWindowTitle(tr("Error receiving number of screens"));
        msgBox.setIcon(QMessageBox::Critical);
        msgBox.setStandardButtons(QMessageBox::Ok);
        msgBox.setText(tr("<br><b>SDL_GetDisplays failed:</b><br><br>") + QString::fromUtf8(SDL_GetError()) + "<br>");
        msgBox.exec();
        return false;
    }

    screenComboBox->clear();
    mResolutionsPerScreen.clear();
    for (std::int32_t i = 0; i < displays; i++) {
        mResolutionsPerScreen.append(getAvailableResolutions(i));
        screenComboBox->addItem(QString(tr("Screen ")) + QString::number(i + 1));
    }
    screenChanged(0);

    // Disconnect from SDL processes
    quitSDL();

    return true;
}

bool Launcher::GraphicsPage::loadSettings() {
    if (!setupSDL()) {
        return false;
    }

    // Visuals

    const std::int32_t vsync = Settings::video().mVsyncMode;

    vSyncComboBox->setCurrentIndex(vsync);

    const Settings::WindowMode windowMode = Settings::video().mWindowMode;

    windowModeComboBox->setCurrentIndex(static_cast<std::int32_t>(windowMode));
    handleWindowModeChange(windowMode);

    if (Settings::video().mWindowBorder) {
        windowBorderCheckBox->setCheckState(Qt::Checked);
    }

    // The list offers every mode the setting can hold
    rayTracingUpscaleComboBox->setCurrentIndex(
        static_cast<std::int32_t>(Common::menuIndex(Upscaling::sUpscaleMenu, Settings::rtx().mUpscale.get()).value())
    );

    // A kind the box does not list shows nothing chosen, and saving leaves the setting alone.
    const auto upscaler
        = std::ranges::find(mUpscalers, Upscaling::launcherUpscaler(Settings::rtx().mUpscaler.get(), mDlssInstalled));
    rayTracingUpscalerComboBox->setCurrentIndex(
        upscaler != mUpscalers.end() ? static_cast<std::int32_t>(std::distance(mUpscalers.begin(), upscaler)) : -1
    );
    // Said here as well, since a box already at the saved entry signals no change.
    slotUpscalerChanged(rayTracingUpscalerComboBox->currentIndex());

    // The box holds whole cells from the menu's fewest, so it shows nought or 4.5 as another value:
    // saveSettings writes the reach only when the player moved it
    rayTracingDistantLandSpinBox->setValue(static_cast<std::int32_t>(std::lround(Settings::rtx().mDistantLandCells)));
    mLoadedDistantLandCells = rayTracingDistantLandSpinBox->value();

    const std::int32_t width = Settings::video().mResolutionX;
    const std::int32_t height = Settings::video().mResolutionY;
    QString resolution = QString::number(width) + QString(" × ") + QString::number(height);
    screenComboBox->setCurrentIndex(Settings::video().mScreen);

    // Native is the list's first item, and a side of nought in the settings
    const std::int32_t listed = resolutionComboBox->findText(resolution, Qt::MatchStartsWith);
    switch (Framing::resolutionPickOf(osg::Vec2i(width, height), listed != -1)) {
        case Framing::ResolutionPick::Native:
            standardRadioButton->toggle();
            resolutionComboBox->setCurrentIndex(0);
            break;
        case Framing::ResolutionPick::Listed:
            standardRadioButton->toggle();
            resolutionComboBox->setCurrentIndex(listed);
            break;
        case Framing::ResolutionPick::Custom:
            customRadioButton->toggle();
            customWidthSpinBox->setValue(width);
            customHeightSpinBox->setValue(height);
            break;
    }

    const float fpsLimit = Settings::video().mFramerateLimit;
    if (fpsLimit != 0) {
        framerateLimitCheckBox->setCheckState(Qt::Checked);
        framerateLimitSpinBox->setValue(fpsLimit);
    }

    return true;
}

void Launcher::GraphicsPage::saveSettings() {
    // Visuals

    Settings::video().mVsyncMode.set(static_cast<SDLUtil::VSyncMode>(vSyncComboBox->currentIndex()));
    Settings::video().mWindowMode.set(static_cast<Settings::WindowMode>(windowModeComboBox->currentIndex()));
    Settings::video().mWindowBorder.set(windowBorderCheckBox->checkState() == Qt::Checked);

    // Nothing chosen leaves the setting alone
    const std::int32_t chosenIndex = rayTracingUpscaleComboBox->currentIndex();
    if (chosenIndex >= 0) {
        if (const std::optional<Upscaling::Upscale> chosen
            = Common::menuValue(Upscaling::sUpscaleMenu, static_cast<std::size_t>(chosenIndex))) {
            Settings::rtx().mUpscale.set(*chosen);
        }
    }
    if (const std::int32_t chosenUpscaler = rayTracingUpscalerComboBox->currentIndex();
        chosenUpscaler >= 0 && std::cmp_less(chosenUpscaler, mUpscalers.size())) {
        // A disabled entry can still be the model's current row after the library was removed;
        // writing `dlss` there would leave a configuration the game must refuse to start.
        Settings::rtx().mUpscaler.set(
            Upscaling::launcherUpscaler(mUpscalers[static_cast<std::size_t>(chosenUpscaler)], mDlssInstalled)
        );
    }
    if (rayTracingDistantLandSpinBox->value() != mLoadedDistantLandCells) {
        Settings::rtx().mDistantLandCells.set(static_cast<float>(rayTracingDistantLandSpinBox->value()));
    }

    // Native is the list's first item: what was typed into the custom sides is not what it saves.
    const Framing::ResolutionPick pick = customRadioButton->isChecked() ? Framing::ResolutionPick::Custom
        : resolutionComboBox->currentIndex() > 0                        ? Framing::ResolutionPick::Listed
                                                                        : Framing::ResolutionPick::Native;
    const osg::Vec2i picked = Framing::resolutionPicked(
        pick, resolutionComboBox->currentText().simplified().toStdString(),
        osg::Vec2i(customWidthSpinBox->value(), customHeightSpinBox->value())
    );

    Settings::video().mResolutionX.set(picked.x());
    Settings::video().mResolutionY.set(picked.y());
    Settings::video().mScreen.set(screenComboBox->currentIndex());

    if (framerateLimitCheckBox->checkState() != Qt::Unchecked) {
        Settings::video().mFramerateLimit.set(static_cast<float>(framerateLimitSpinBox->value()));
    } else if (Settings::video().mFramerateLimit != 0) {
        Settings::video().mFramerateLimit.set(0);
    }
}

QStringList Launcher::GraphicsPage::getAvailableResolutions(std::int32_t screen) {
    QStringList result;
    for (const SDLUtil::DisplayResolution& mode : SDLUtil::displayResolutions(SDLUtil::displayAt(screen))) {
        result.append(QString::fromStdString(Framing::getResolutionText(mode.mWidth, mode.mHeight)));
    }
    return result;
}

QRect Launcher::GraphicsPage::getMaximumResolution() {
    QRect max;

    for (QScreen* screen : QGuiApplication::screens()) {
        QRect res = screen->geometry();
        if (res.width() > max.width()) {
            max.setWidth(static_cast<std::int32_t>(res.width() * screen->devicePixelRatio()));
        }
        if (res.height() > max.height()) {
            max.setHeight(static_cast<std::int32_t>(res.height() * screen->devicePixelRatio()));
        }
    }
    return max;
}

void Launcher::GraphicsPage::screenChanged(std::int32_t screen) {
    if (screen >= 0) {
        resolutionComboBox->clear();
        resolutionComboBox->addItem(tr("Native"));
        resolutionComboBox->addItems(mResolutionsPerScreen[screen]);
    }
}

void Launcher::GraphicsPage::slotFullScreenChanged(std::int32_t mode) {
    handleWindowModeChange(static_cast<Settings::WindowMode>(mode));
}

void Launcher::GraphicsPage::handleWindowModeChange(Settings::WindowMode mode) {
    // The resolution is the frame's in every mode, so the border alone depends on it
    const bool windowed = mode == Settings::WindowMode::Windowed;
    windowBorderCheckBox->setEnabled(windowed);
    windowBorderCheckBox->setToolTip(windowed ? QString() : tr("Window border is available only in Windowed mode."));
}

void Launcher::GraphicsPage::slotStandardToggled(bool checked) {
    if (checked) {
        resolutionComboBox->setEnabled(true);
        customWidthSpinBox->setEnabled(false);
        customHeightSpinBox->setEnabled(false);
    } else {
        resolutionComboBox->setEnabled(false);
        customWidthSpinBox->setEnabled(true);
        customHeightSpinBox->setEnabled(true);
    }
}

void Launcher::GraphicsPage::slotFramerateLimitToggled(bool checked) {
    framerateLimitSpinBox->setEnabled(checked);
}

void Launcher::GraphicsPage::slotUpscalerChanged(std::int32_t index) {
    // Its value stays as it is, for when an upscaler is chosen again.
    rayTracingUpscaleComboBox->setEnabled(
        index < 0 || std::cmp_greater_equal(index, mUpscalers.size())
        || mUpscalers[static_cast<std::size_t>(index)] != Upscaling::UpscalerChoice::Off
    );
}
