#include "ui/playback/PlaybackSpeedWidget.h"

#include <array>
#include <cmath>
#include <limits>

#include <QEasingCurve>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QSlider>
#include <QStyle>
#include <QVBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QSignalBlocker>
#include <QVariantAnimation>
#include <QToolButton>

#include "core/playback/RosbagPlaybackTypes.h"

#include "ui/theme/UiScaleManager.h"
#include "ui/theme/UiThemeManager.h"

namespace autoviz::ui::playback {
namespace {
constexpr std::array<double, 6> kRates = {0.25, 0.5, 1.0, 2.0, 4.0, 8.0};

qreal scaled(qreal value)
{
    return autoviz::ui::theme::UiScaleManager::instance().scaled(static_cast<int>(value));
}

QString spinBoxStyle(const theme::ThemePalette& palette)
{
    const QColor background = palette.dark ? QColor(255, 255, 255, 18) : QColor(248, 250, 252, 222);
    const QColor border = palette.dark ? QColor(255, 255, 255, 30) : QColor(23, 32, 42, 30);
    return QStringLiteral(
               "QDoubleSpinBox#playbackRateSpin {"
               " color: %1; background-color: rgba(%2, %3, %4, %5);"
               " border: 1px solid rgba(%6, %7, %8, %9); border-radius: %10px;"
               " padding: 0px %11px; font-weight: 600; }"
               "QDoubleSpinBox#playbackRateSpin:focus { border-color: rgba(%12, %13, %14, %15); }")
        .arg(palette.text.name())
        .arg(background.red())
        .arg(background.green())
        .arg(background.blue())
        .arg(background.alpha())
        .arg(border.red())
        .arg(border.green())
        .arg(border.blue())
        .arg(border.alpha())
        .arg(qRound(scaled(10)))
        .arg(qRound(scaled(8)))
        .arg(palette.accent.red())
        .arg(palette.accent.green())
        .arg(palette.accent.blue())
        .arg(palette.dark ? 145 : 120);
}

// A track click picks a time directly, instead of moving one page. Tracking is
// disabled so only releasing the mouse performs the potentially expensive seek.
class TimelineSlider final : public QSlider {
public:
    explicit TimelineSlider(QWidget* parent) : QSlider(Qt::Horizontal, parent)
    {
        setObjectName("playbackProgress");
        setAccessibleName(tr("回放进度"));
        setToolTip(tr("点击或拖动定位"));
        setCursor(Qt::PointingHandCursor);
        setTracking(false);
        setRange(0, 1000000);
        setFixedHeight(qRound(scaled(20)));
    }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton) return;
        setSliderDown(true);
        moveTo(event);
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (isSliderDown()) moveTo(event);
    }
    void mouseReleaseEvent(QMouseEvent* event) override
    {
        if (!isSliderDown() || event->button() != Qt::LeftButton) return;
        moveTo(event);
        setSliderDown(false);
    }

private:
    void moveTo(QMouseEvent* event)
    {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const int x = qRound(event->position().x());
#else
        const int x = event->pos().x();
#endif
        const int radius = qRound(scaled(6));
        setSliderPosition(QStyle::sliderValueFromPosition(minimum(), maximum(),
                          x - radius, qMax(1, width() - 2 * radius)));
        event->accept();
    }
};

constexpr int kSkipSeconds = 15;
enum class TransportIcon { Restart, Backward, Pause, Play, Forward };

// Draw on a logical grid so the arrows and digits stay legible on high-DPI screens.
class TransportButton final : public QToolButton {
public:
    TransportButton(TransportIcon icon, const QString& name, const QString& hint, QWidget* parent)
        : QToolButton(parent), m_icon(icon)
    {
        setObjectName(name);
        setToolTip(hint);
        setAccessibleName(hint);
        setCursor(Qt::PointingHandCursor);
        setFocusPolicy(Qt::StrongFocus);
        const int side = qRound(scaled(34));
        setFixedSize(side, side);
        setAutoRaise(true);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        const theme::ThemePalette colors = theme::UiThemeManager::instance().effectivePalette();
        const bool primary = m_icon == TransportIcon::Pause;
        const TransportIcon icon = primary && isChecked() ? TransportIcon::Play : m_icon;
        const bool hovered = isEnabled() && underMouse();
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(width() / 34.0, height() / 34.0);
        if (!isEnabled()) painter.setOpacity(0.40);
        QColor background = primary ? colors.accent : colors.selection;
        if (isDown()) background = background.darker(120);
        else if (hovered && primary) background = background.lighter(110);
        else if (!primary && !hovered) background = Qt::transparent;
        painter.setPen(hasFocus() ? QPen(colors.text, 1.2) : QPen(Qt::NoPen));
        painter.setBrush(background);
        painter.drawEllipse(QRectF(1, 1, 32, 32));

        const QColor ink = primary ? (colors.dark ? QColor("#102132") : QColor(Qt::white)) : colors.text;
        painter.setPen(Qt::NoPen);
        painter.setBrush(ink);
        if (icon == TransportIcon::Pause) {
            painter.drawRoundedRect(QRectF(11, 10, 4, 14), 1, 1);
            painter.drawRoundedRect(QRectF(19, 10, 4, 14), 1, 1);
            return;
        }
        if (icon == TransportIcon::Play) {
            painter.drawPolygon(QPolygonF() << QPointF(12, 9) << QPointF(25, 17) << QPointF(12, 25));
            return;
        }
        painter.save();
        if (icon == TransportIcon::Forward) {
            painter.translate(34, 0);
            painter.scale(-1, 1);
        }
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(ink, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawArc(QRectF(6.5, 8, 21, 21), -210 * 16, 300 * 16);
        painter.drawPolyline(QPolygonF() << QPointF(20, 4) << QPointF(16, 8) << QPointF(20, 12));
        painter.restore();
        if (icon == TransportIcon::Restart) {
            painter.drawPolygon(QPolygonF() << QPointF(14, 13.5) << QPointF(22, 18.5) << QPointF(14, 23.5));
        } else {
            QFont digits = font();
            digits.setPixelSize(11);
            digits.setBold(true);
            painter.setFont(digits);
            painter.setPen(ink);
            painter.drawText(QRectF(6, 9, 22, 20), Qt::AlignCenter, QString::number(kSkipSeconds));
        }
    }

private:
    const TransportIcon m_icon;
};
}  // namespace

PillRateSlider::PillRateSlider(QWidget* parent)
    : QWidget(parent)
{
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAccessibleName(tr("播放速度档位"));

    m_snapAnimation = new QVariantAnimation(this);
    m_snapAnimation->setDuration(140);
    m_snapAnimation->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_snapAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        setHandlePosition(value.toReal());
    });

    m_scaleAnimation = new QVariantAnimation(this);
    m_scaleAnimation->setDuration(110);
    m_scaleAnimation->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_scaleAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        setHandleScale(value.toReal());
    });
}

void PillRateSlider::setIndex(int index, bool animate)
{
    snapToIndex(index, animate);
}

int PillRateSlider::index() const
{
    return m_index;
}

QSize PillRateSlider::sizeHint() const
{
    // 29 px 手柄两侧各占约 14.5 px，胶囊有效轨道约为原来的 68%。
    return {qRound(scaled(233)), qRound(scaled(36))};
}

QSize PillRateSlider::minimumSizeHint() const
{
    return {qRound(scaled(82)), sizeHint().height()};
}

void PillRateSlider::paintEvent(QPaintEvent*)
{
    const auto palette = theme::UiThemeManager::instance().effectivePalette();
    const qreal handleDiameter = scaled(29);
    const qreal trackHeight = scaled(18);
    const qreal sideInset = handleDiameter / 2.0;
    const QRectF track(sideInset, (height() - trackHeight) / 2.0,
                       qMax<qreal>(1.0, width() - handleDiameter), trackHeight);
    const qreal handleX = track.left() + m_handlePosition * track.width();

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    painter.setPen(Qt::NoPen);
    painter.setBrush(palette.dark ? QColor("#424247") : QColor("#E2E6EB"));
    painter.drawRoundedRect(track, trackHeight / 2.0, trackHeight / 2.0);

    QRectF selected = track;
    selected.setRight(qMax(track.left() + trackHeight / 2.0, handleX));
    QColor selectedColor = palette.accent;
    selectedColor.setAlpha(palette.dark ? 235 : 225);
    painter.setBrush(selectedColor);
    painter.drawRoundedRect(selected, trackHeight / 2.0, trackHeight / 2.0);

    const qreal dotRadius = scaled(2.0);
    for (int item = 0; item < static_cast<int>(kRates.size()); ++item) {
        const qreal x = track.left() + positionForIndex(item) * track.width();
        QColor dot = item <= m_index ? QColor(255, 255, 255, 155) : palette.mutedText;
        dot.setAlpha(item <= m_index ? 155 : 115);
        painter.setBrush(dot);
        painter.drawEllipse(QPointF(x, track.center().y()), dotRadius, dotRadius);
    }

    const qreal radius = handleDiameter * m_handleScale / 2.0;
    painter.setBrush(QColor(0, 0, 0, palette.dark ? 65 : 32));
    painter.drawEllipse(QPointF(handleX, track.center().y() + scaled(2)), radius + scaled(1.5), radius + scaled(1.5));
    painter.setPen(QPen(palette.dark ? QColor("#D7D9DF") : QColor("#B7C0CA"), scaled(1)));
    painter.setBrush(palette.dark ? QColor("#FAFAFC") : QColor("#FFFFFF"));
    painter.drawEllipse(QPointF(handleX, track.center().y()), radius, radius);
}

void PillRateSlider::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    setFocus(Qt::MouseFocusReason);
    m_pressed = true;
    m_snapAnimation->stop();
    setVisualScale(0.94);
    event->accept();
}

void PillRateSlider::mouseMoveEvent(QMouseEvent* event)
{
    if (!m_pressed || !(event->buttons() & Qt::LeftButton)) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    const qreal handleInset = (width() - scaled(29)) / 2.0;
    const qreal position = qBound<qreal>(0.0, (
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                                                  event->position().x()
#else
                                                  event->localPos().x()
#endif
                                                  - handleInset)
                                                  / qMax<qreal>(1.0, width() - scaled(29)), 1.0);
    setHandlePosition(position);
    const int nextIndex = indexForPosition(position);
    if (nextIndex != m_index) {
        m_index = nextIndex;
        emit indexChanged(m_index);
    }
    event->accept();
}

void PillRateSlider::mouseReleaseEvent(QMouseEvent* event)
{
    if (!m_pressed || event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    m_pressed = false;
    setVisualScale(underMouse() ? 1.06 : 1.0);
    const qreal handleInset = (width() - scaled(29)) / 2.0;
    const qreal position = qBound<qreal>(0.0, (
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                                                  event->position().x()
#else
                                                  event->localPos().x()
#endif
                                                  - handleInset)
                                                  / qMax<qreal>(1.0, width() - scaled(29)), 1.0);
    snapToIndex(indexForPosition(position), true);
    event->accept();
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void PillRateSlider::enterEvent(QEnterEvent* event)
#else
void PillRateSlider::enterEvent(QEvent* event)
#endif
{
    if (!m_pressed) {
        setVisualScale(1.06);
    }
    QWidget::enterEvent(event);
}

void PillRateSlider::leaveEvent(QEvent* event)
{
    if (!m_pressed) {
        setVisualScale(1.0);
    }
    QWidget::leaveEvent(event);
}

void PillRateSlider::keyPressEvent(QKeyEvent* event)
{
    if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Down) {
        snapToIndex(m_index - 1, true);
        event->accept();
        return;
    }
    if (event->key() == Qt::Key_Right || event->key() == Qt::Key_Up) {
        snapToIndex(m_index + 1, true);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

qreal PillRateSlider::handlePosition() const
{
    return m_handlePosition;
}

void PillRateSlider::setHandlePosition(qreal position)
{
    m_handlePosition = qBound<qreal>(0.0, position, 1.0);
    update();
}

qreal PillRateSlider::handleScale() const
{
    return m_handleScale;
}

void PillRateSlider::setHandleScale(qreal scale)
{
    m_handleScale = scale;
    update();
}

qreal PillRateSlider::positionForIndex(int index) const
{
    return static_cast<qreal>(qBound(0, index, static_cast<int>(kRates.size()) - 1))
           / static_cast<qreal>(kRates.size() - 1);
}

int PillRateSlider::indexForPosition(qreal position) const
{
    return qBound(0, qRound(position * static_cast<qreal>(kRates.size() - 1)), static_cast<int>(kRates.size()) - 1);
}

void PillRateSlider::setVisualScale(qreal target)
{
    m_scaleAnimation->stop();
    m_scaleAnimation->setStartValue(m_handleScale);
    m_scaleAnimation->setEndValue(target);
    m_scaleAnimation->start();
}

void PillRateSlider::snapToIndex(int index, bool animate)
{
    const int boundedIndex = qBound(0, index, static_cast<int>(kRates.size()) - 1);
    const qreal target = positionForIndex(boundedIndex);
    m_snapAnimation->stop();
    if (animate) {
        m_snapAnimation->setStartValue(m_handlePosition);
        m_snapAnimation->setEndValue(target);
        m_snapAnimation->start();
    } else {
        setHandlePosition(target);
    }
    if (m_index != boundedIndex) {
        m_index = boundedIndex;
        emit indexChanged(m_index);
    }
}

PlaybackSpeedWidget::PlaybackSpeedWidget(QWidget* parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("playbackSpeedOverlay"));
    setAccessibleName(tr("回放控制"));
    setFrameShape(QFrame::NoFrame);

    const theme::UiScaleManager& scale = theme::UiScaleManager::instance();
    QVBoxLayout* panel = new QVBoxLayout(this);
    panel->setContentsMargins(scale.scaled(14), scale.scaled(7), scale.scaled(14), scale.scaled(9));
    panel->setSpacing(0);
    QHBoxLayout* speed = new QHBoxLayout;
    speed->setSpacing(scale.scaled(6));
    panel->addLayout(speed);
    panel->addSpacing(scale.scaled(4));
    QHBoxLayout* buttons = new QHBoxLayout;
    buttons->setSpacing(0);
    panel->addLayout(buttons);
    panel->addSpacing(scale.scaled(4));

    QToolButton* restart = new TransportButton(TransportIcon::Restart, "playbackRestart",
                                               tr("重新播放"), this);
    QToolButton* back = new TransportButton(TransportIcon::Backward, "playbackBack",
                                            tr("后退 %1 秒").arg(kSkipSeconds), this);
    m_pause = new TransportButton(TransportIcon::Pause, "playbackPause", tr("暂停"), this);
    m_pause->setCheckable(true);
    m_forward = new TransportButton(TransportIcon::Forward, "playbackForward",
                                    tr("前进 %1 秒").arg(kSkipSeconds), this);
    buttons->addStretch(1);
    for (QToolButton* button : {restart, back, m_pause, m_forward}) {
        buttons->addWidget(button);
        buttons->addStretch(button == m_forward ? 1 : 2);
    }
    connect(restart, &QToolButton::clicked, this, &PlaybackSpeedWidget::restartRequested);
    connect(back, &QToolButton::clicked, this, [this] { emit skipRequested(-kSkipSeconds); });
    connect(m_forward, &QToolButton::clicked, this, [this] { emit skipRequested(kSkipSeconds); });
    connect(m_pause, &QToolButton::clicked, this, &PlaybackSpeedWidget::pauseRequested);

    m_slider = new PillRateSlider(this);
    m_slider->setToolTip(tr("播放速度"));

    m_spin = new QDoubleSpinBox(this);
    m_spin->setObjectName(QStringLiteral("playbackRateSpin"));
    m_spin->setRange(0.1, 8.0);
    m_spin->setDecimals(2);
    m_spin->setSingleStep(0.05);
    m_spin->setValue(1.0);
    m_spin->setSuffix(QStringLiteral("×"));
    m_spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_spin->setAlignment(Qt::AlignCenter);
    m_spin->setFixedSize(scale.scaled(62), scale.scaled(28));
    m_spin->setFont(scale.font(scale.fontSizeNormal(), QFont::DemiBold));
    m_spin->setToolTip(tr("可输入 0.10× 到 8.00×"));

    speed->addWidget(m_slider, 1);
    speed->addWidget(m_spin);

    m_progress = new TimelineSlider(this);
    panel->addWidget(m_progress);
    QHBoxLayout* times = new QHBoxLayout;
    m_elapsed = new QLabel("00:00", this);
    m_elapsed->setObjectName("playbackElapsed");
    m_elapsed->setAccessibleName(tr("当前位置"));
    m_total = new QLabel("00:00", this);
    m_total->setObjectName("playbackDuration");
    m_total->setAccessibleName(tr("总时长"));
    m_elapsed->setFont(scale.font(scale.fontSizeSmall(), QFont::DemiBold));
    m_total->setFont(scale.font(scale.fontSizeSmall()));
    times->addWidget(m_elapsed);
    times->addStretch();
    times->addWidget(m_total);
    panel->addLayout(times);
    applyTheme(theme::UiThemeManager::instance().effectivePalette());
    connect(m_progress, &QSlider::sliderMoved, this, [this](int value) {
        m_elapsed->setText(autoviz::playback::playbackClockText(timeAt(value)));
    });
    connect(m_progress, &QSlider::valueChanged, this, [this](int value) {
        if (m_durationNs > 0) emit seekRequested(timeAt(value));
    });

    connect(m_slider, &PillRateSlider::indexChanged, this, [this](int index) {
        const double rate = kRates[static_cast<std::size_t>(index)];
        const QSignalBlocker blocker(m_spin);
        m_spin->setValue(rate);
        emit rateChanged(rate);
    });
    connect(m_spin,
            qOverload<double>(&QDoubleSpinBox::valueChanged),
            this,
            [this](double rate) {
                const QSignalBlocker blocker(m_slider);
                m_slider->setIndex(nearestStep(rate));
                emit rateChanged(rate);
            });
}

qint64 PlaybackSpeedWidget::timeAt(int value) const
{
    if (value == m_progress->maximum()) return m_durationNs;
    return qRound64(m_durationNs * (double(value) / m_progress->maximum()));
}

void PlaybackSpeedWidget::setPosition(qint64 positionNs, qint64 durationNs)
{
    if (m_progress->isSliderDown()) return;
    const QSignalBlocker blocker(m_progress);
    if (m_durationNs != durationNs) {
        m_durationNs = durationNs;
        m_total->setText(autoviz::playback::playbackClockText(durationNs));
    }
    m_progress->setEnabled(durationNs > 0);
    m_progress->setValue(durationNs > 0 ? qRound(double(positionNs) / durationNs * m_progress->maximum()) : 0);
    m_elapsed->setText(autoviz::playback::playbackClockText(positionNs));
}

void PlaybackSpeedWidget::setPlaybackState(autoviz::playback::PlaybackState state)
{
    using autoviz::playback::PlaybackState;
    if (state == PlaybackState::Validating || state == PlaybackState::Empty
        || state == PlaybackState::Error || state == PlaybackState::Stopped) {
        const QSignalBlocker blocker(m_progress);
        m_progress->setSliderDown(false);
        setPosition(0, 0);
    }
    const bool paused = state == PlaybackState::Paused;
    const bool completed = state == PlaybackState::Completed;
    m_pause->setChecked(paused);
    m_pause->setEnabled(!completed);
    m_forward->setEnabled(!completed);
    const QString hint = completed ? tr("播放已结束") : paused ? tr("继续播放") : tr("暂停");
    m_pause->setToolTip(hint);
    m_pause->setAccessibleName(hint);
}

void PlaybackSpeedWidget::applyTheme(const theme::ThemePalette& palette)
{
    m_spin->setStyleSheet(spinBoxStyle(palette));
    m_elapsed->setStyleSheet(QStringLiteral("color: %1").arg(palette.accent.name()));
    m_total->setStyleSheet(QStringLiteral("color: %1").arg(palette.mutedText.name()));
    m_progress->setStyleSheet(QStringLiteral(
        "QSlider { background: transparent; }"
        "QSlider::groove:horizontal { height: %1px; border-radius: %2px; background: %3; }"
        "QSlider::sub-page:horizontal { border-radius: %2px; background: %4; }"
        "QSlider::handle:horizontal { width: %5px; margin: -%6px 0; border-radius: %7px; background: %4; }"
        "QSlider::handle:horizontal:hover { background: %8; }")
        .arg(scaled(4)).arg(scaled(2)).arg(palette.dark ? "#424247" : "#DCE3EA")
        .arg(palette.accent.name()).arg(scaled(12)).arg(scaled(4)).arg(scaled(6))
        .arg(palette.accent.darker(120).name()));
    update();
}

QSize PlaybackSpeedWidget::sizeHint() const
{
    return {qRound(scaled(276)), layout()->sizeHint().height()};
}

QSize PlaybackSpeedWidget::minimumSizeHint() const
{
    return layout()->minimumSize().expandedTo(QSize(qRound(scaled(212)), 0));
}

void PlaybackSpeedWidget::paintEvent(QPaintEvent* event)
{
    QFrame::paintEvent(event);

    const auto palette = theme::UiThemeManager::instance().effectivePalette();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const qreal borderWidth = qMax<qreal>(1.0, scaled(1));
    const QRectF bounds = QRectF(rect()).adjusted(borderWidth / 2.0,
                                                   borderWidth / 2.0,
                                                   -borderWidth / 2.0,
                                                   -borderWidth / 2.0);
    const QColor background = palette.dark ? QColor(30, 30, 34, 224) : QColor(255, 255, 255, 226);
    const QColor border = palette.dark ? QColor(255, 255, 255, 28) : QColor(23, 32, 42, 24);
    painter.setPen(QPen(border, borderWidth));
    painter.setBrush(background);
    const qreal radius = scaled(14);
    painter.drawRoundedRect(bounds, radius, radius);
}

int PlaybackSpeedWidget::nearestStep(double rate) const
{
    int best = 0;
    double smallestDelta = std::numeric_limits<double>::max();
    for (int index = 0; index < static_cast<int>(kRates.size()); ++index) {
        const double delta = std::abs(rate - kRates[static_cast<std::size_t>(index)]);
        if (delta < smallestDelta) {
            smallestDelta = delta;
            best = index;
        }
    }
    return best;
}

void PlaybackSpeedWidget::setRate(double rate)
{
    const QSignalBlocker sliderBlocker(m_slider);
    const QSignalBlocker spinBlocker(m_spin);
    m_slider->setIndex(nearestStep(rate));
    m_spin->setValue(rate);
}

}  // namespace autoviz::ui::playback
