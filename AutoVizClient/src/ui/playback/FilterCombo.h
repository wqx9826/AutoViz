#pragma once

#include <QComboBox>
#include <QPainter>
#include <QStyleOptionComboBox>
#include <QStylePainter>

namespace autoviz::ui::playback {
// The application theme reserves space for a drop-down twice on some Qt styles.
// Draw the label and chevron in distinct rectangles using the actual font metrics.
class FilterCombo final : public QComboBox {
public:
    explicit FilterCombo(QWidget* parent = nullptr) : QComboBox(parent)
    {
        setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
        setMinimumHeight(fontMetrics().height()+14);
    }

    QSize sizeHint() const override
    {
        int width = 0;
        for (int i=0; i<count(); ++i) width = qMax(width,fontMetrics().horizontalAdvance(itemText(i)));
        return {width + 2*fontMetrics().height()+20,QComboBox::sizeHint().height()};
    }

    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QStylePainter painter(this);
        QStyleOptionComboBox opt;
        initStyleOption(&opt);
        opt.subControls = QStyle::SC_ComboBoxFrame;
        painter.drawComplexControl(QStyle::CC_ComboBox,opt);
        const int h = fontMetrics().height();
        const QRect content = rect().adjusted(10,0,-h-14,0);
        painter.setPen(opt.palette.color(QPalette::ButtonText));
        painter.drawText(content,Qt::AlignVCenter|Qt::AlignLeft,
                         fontMetrics().elidedText(currentText(),Qt::ElideRight,content.width()));
        painter.setRenderHint(QPainter::Antialiasing);
        const QPointF center(width()-10-h/2.,height()/2.);
        const qreal d = h*0.23;
        painter.setPen(QPen(opt.palette.color(QPalette::ButtonText),1.6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        const QPointF points[] = {center+QPointF(-d,-d/2),center+QPointF(0,d/2),center+QPointF(d,-d/2)};
        painter.drawPolyline(points,3);
    }
};
}
