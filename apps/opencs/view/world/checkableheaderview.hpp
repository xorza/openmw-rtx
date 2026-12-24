#pragma once

#include <cstdint>

#include <QHeaderView>

class QCheckBox;
class QPainter;

namespace CSVWorld
{
    class CheckableHeaderView final : public QHeaderView
    {
        QCheckBox* mCheckBox;

        std::int32_t headerMargin() const;

        std::int32_t sectionLabelOffset(std::int32_t margin) const;

        void updateCheckBoxGeometry();

    public:
        explicit CheckableHeaderView(QWidget* parent, const QString& checkBoxObjectName, const QString& toolTip);

        QCheckBox* checkBox() const;

    protected:
        void updateGeometries() override;

        QSize sectionSizeFromContents(std::int32_t logicalIndex) const override;

        void paintSection(QPainter* painter, const QRect& rect, std::int32_t logicalIndex) const override;
    };
}
