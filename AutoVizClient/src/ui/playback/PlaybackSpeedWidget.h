#pragma once

#include <QFrame>
#include <QWidget>

class QDoubleSpinBox;
class QLabel;
class QSlider;
class QVariantAnimation;
class QToolButton;
namespace autoviz::ui::theme { struct ThemePalette; }
namespace autoviz::playback { enum class PlaybackState; }

namespace autoviz::ui::playback {

class PillRateSlider final : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal handlePosition READ handlePosition WRITE setHandlePosition)
    Q_PROPERTY(qreal handleScale READ handleScale WRITE setHandleScale)

public:
    explicit PillRateSlider(QWidget* parent = nullptr);

    void setIndex(int index, bool animate = false);
    int index() const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void indexChanged(int index);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void enterEvent(QEnterEvent* event) override;
#else
    void enterEvent(QEvent* event) override;
#endif
    void leaveEvent(QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;

private:
    qreal handlePosition() const;
    void setHandlePosition(qreal position);
    qreal handleScale() const;
    void setHandleScale(qreal scale);
    qreal positionForIndex(int index) const;
    int indexForPosition(qreal position) const;
    void setVisualScale(qreal target);
    void snapToIndex(int index, bool animate);

    int m_index = 2;
    qreal m_handlePosition = 0.4;
    qreal m_handleScale = 1.0;
    bool m_pressed = false;
    QVariantAnimation* m_snapAnimation = nullptr;
    QVariantAnimation* m_scaleAnimation = nullptr;
};

class PlaybackSpeedWidget final : public QFrame {
    Q_OBJECT
public:
    explicit PlaybackSpeedWidget(QWidget* parent=nullptr);
    void setRate(double rate);
    void setPosition(qint64 positionNs, qint64 durationNs);
    void setPlaybackState(autoviz::playback::PlaybackState state);
    void applyTheme(const theme::ThemePalette& palette);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void rateChanged(double rate);
    void pauseRequested(bool pause);
    void skipRequested(int seconds);
    void restartRequested();
    void seekRequested(qint64 positionNs);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    int nearestStep(double rate) const;
    qint64 timeAt(int value) const;
    qint64 m_durationNs = 0;
    QSlider* m_progress = nullptr;
    QLabel* m_elapsed = nullptr;
    QLabel* m_total = nullptr;
    QToolButton* m_pause = nullptr;
    QToolButton* m_forward = nullptr;
    PillRateSlider* m_slider = nullptr;
    QDoubleSpinBox* m_spin = nullptr;
};

}  // namespace autoviz::ui::playback
