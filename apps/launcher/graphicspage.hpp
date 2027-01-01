#pragma once

#include <cstdint>
#include <memory>
#include <span>

#include <components/dlss/dlss.hpp>
#include <components/settings/windowmode.hpp>
#include <components/upscaling/upscaling.hpp>

#include "ui_graphicspage.h"

class QNetworkAccessManager;

namespace Disk {
class FileSystem;
}

namespace Files {
struct ConfigurationManager;
}

namespace Launcher {
class GraphicsSettings;

class GraphicsPage : public QWidget, private Ui::GraphicsPage {
    Q_OBJECT

public:
    /// @param dlss where the DLSS library is looked for and downloaded to, as the configuration
    ///        names the folders.
    GraphicsPage(Disk::FileSystem& disk, DlssLibrary::Folders dlss, QWidget* parent = nullptr);
    ~GraphicsPage() override;

    void saveSettings();
    bool loadSettings();

public slots:
    void screenChanged(std::int32_t screen);

private slots:
    void slotFullScreenChanged(std::int32_t mode);
    void slotStandardToggled(bool checked);
    void slotFramerateLimitToggled(bool checked);
    void slotUpscalerChanged(std::int32_t index);
    void downloadDlss();
    void readDlssDownload();
    void finishDlssDownload();

private:
    struct DlssDownload;

    void buildUpscalerItems();
    void refreshDlssState();
    void setDlssItemEnabled(bool enabled);

    QVector<QStringList> mResolutionsPerScreen;

    /// What the upscaler box lists, a prefix of `Upscaling::sUpscalerMenu`: DLSS where the build has
    /// it and the machine has an NVIDIA adapter.
    std::span<const Upscaling::UpscalerChoice> mUpscalers;

    Disk::FileSystem& mDisk;
    DlssLibrary::Folders mDlssFolders;
    QNetworkAccessManager* mNetwork = nullptr;

    /// The DLSS download under way, or nothing: one at a time.
    std::unique_ptr<DlssDownload> mDlssDownload;

    bool mDlssInstalled = false;
    std::int32_t mLoadedDistantLandCells = 0;

    static QStringList getAvailableResolutions(std::int32_t screen);
    static QRect getMaximumResolution();

    bool setupSDL();
    void handleWindowModeChange(Settings::WindowMode mode);
};
} // namespace Launcher
