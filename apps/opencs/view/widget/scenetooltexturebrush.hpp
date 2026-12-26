#pragma once

#include <cstdint>

#include <QFrame>
#include <QGroupBox>

#include <components/esm/refid.hpp>

#include "brushshapes.hpp"
#include "scenetool.hpp"

class QDragEnterEvent;
class QDropEvent;
class QHBoxLayout;
class QLabel;
class QObject;
class QPoint;
class QPushButton;
class QSlider;
class QSpinBox;
class QWidget;

namespace CSVRender
{
    class TerrainTextureMode;
}

namespace CSMDoc
{
    class Document;
}

namespace CSVWidget
{
    class SceneToolbar;
    class SceneToolListPanel;

    /// \brief Layout-box for some brush button settings
    class BrushSizeControls : public QGroupBox
    {
        Q_OBJECT

    public:
        BrushSizeControls(const QString& title, QWidget* parent);

    private:
        QHBoxLayout* mLayoutSliderSize;
        QSlider* mBrushSizeSlider;
        QSpinBox* mBrushSizeSpinBox;

        friend class SceneToolTextureBrush;
        friend class CSVRender::TerrainTextureMode;
    };

    /// \brief Brush settings window
    class TextureBrushWindow : public QFrame
    {
        Q_OBJECT

    public:
        explicit TextureBrushWindow(CSMDoc::Document& document, QWidget* parent = nullptr);
        void configureButtonInitialSettings(QPushButton* button);

        const QString toolTipPoint = "Paint single point";
        const QString toolTipSquare = "Paint with square brush";
        const QString toolTipCircle = "Paint with circle brush";
        const QString toolTipCustom = "Paint custom selection (not implemented yet)";

    private:
        CSVWidget::BrushShape mBrushShape = CSVWidget::BrushShape_Point;
        std::int32_t mBrushSize = 1;
        ESM::RefId mBrushTexture;
        CSMDoc::Document& mDocument;
        QLabel* mSelectedBrush;
        QGroupBox* mHorizontalGroupBox;
        QPushButton* mButtonPoint;
        QPushButton* mButtonSquare;
        QPushButton* mButtonCircle;
        QPushButton* mButtonCustom;
        BrushSizeControls* mSizeSliders;

        QString getBrushTextureLabel() const;

        friend class SceneToolTextureBrush;
        friend class CSVRender::TerrainTextureMode;

    public slots:
        void setBrushTexture(ESM::RefId brushTexture);
        void setBrushShape();
        void setBrushSize(std::int32_t brushSize);

    signals:
        void passBrushSize(std::int32_t brushSize);
        void passBrushShape(CSVWidget::BrushShape brushShape);
        void passTextureId(ESM::RefId brushTexture);
    };

    class SceneToolTextureBrush : public SceneTool
    {
        Q_OBJECT

        QString mToolTip;
        CSMDoc::Document& mDocument;
        SceneToolListPanel* mPanel;
        std::vector<ESM::RefId> mBrushHistory;
        TextureBrushWindow* mTextureBrushWindow;

    private:
        void adjustToolTips();

    public:
        SceneToolTextureBrush(SceneToolbar* parent, QString toolTip, CSMDoc::Document& document);

        void showPanel(const QPoint& position) override;
        void updatePanel();

        void dropEvent(QDropEvent* event) override;
        void dragEnterEvent(QDragEnterEvent* event) override;

        friend class CSVRender::TerrainTextureMode;

    public slots:
        void setButtonIcon(CSVWidget::BrushShape brushShape);
        void updateBrushHistory(ESM::RefId mBrushTexture);
        void activate() override;

    private slots:
        void selectRow(std::int32_t row);
        void removeRow(std::int32_t row);

    signals:
        void passEvent(QDropEvent* event);
        void passEvent(QDragEnterEvent* event);
        void passTextureId(ESM::RefId brushTexture);
    };
}
