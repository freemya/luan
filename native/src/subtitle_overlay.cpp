#include "subtitle_overlay.h"

#include <QLabel>
#include <QVBoxLayout>
#include <QGuiApplication>
#include <QScreen>
#include <QFont>
#include <QMouseEvent>
#include <QSettings>

SubtitleOverlay::SubtitleOverlay(QWidget *parent) : QWidget(parent) {
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                   Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(22, 12, 22, 12);
    label_ = new QLabel(this);
    label_->setAlignment(Qt::AlignCenter);
    label_->setWordWrap(true);
    QSettings settings;
    fontSize_ = settings.value("subtitle/fontSize", 19).toInt();
    const QPoint savedPosition = settings.value("subtitle/position").toPoint();
    userPositioned_ = settings.contains("subtitle/position");
    if (userPositioned_) move(savedPosition);
    QFont font(QStringLiteral("Microsoft YaHei UI"), fontSize_, QFont::DemiBold);
    label_->setFont(font);
    label_->setStyleSheet(QStringLiteral("QLabel { color: white; background: transparent; }"));
    layout->addWidget(label_);
    setStyleSheet(QStringLiteral("SubtitleOverlay { background: rgba(12, 16, 26, 220); border: 1px solid rgba(120,160,210,150); border-radius: 12px; }"));
    setOpacity(opacity_);
}

void SubtitleOverlay::setOpacity(qreal opacity) {
    opacity_ = qBound<qreal>(0.25, opacity, 1.0);
    setWindowOpacity(opacity_);
}

void SubtitleOverlay::setDefaultScreen(QScreen *screen) {
    defaultScreen_ = screen;
}

void SubtitleOverlay::setFontSize(int points) {
    fontSize_ = qBound(12, points, 36);
    QFont font = label_->font();
    font.setPointSize(fontSize_);
    label_->setFont(font);
    adjustSize();
    QSettings settings;
    settings.setValue("subtitle/fontSize", fontSize_);
}

void SubtitleOverlay::setSubtitle(const QString &original, const QString &translated, bool showOriginal) {
    label_->setText(showOriginal ? original + QLatin1Char('\n') + translated : translated);
    adjustSize();
    if (userPositioned_ && !QGuiApplication::screenAt(frameGeometry().center())) {
        userPositioned_ = false;
        QSettings settings;
        settings.remove("subtitle/position");
    }
    if (!userPositioned_) {
        QScreen *screen = defaultScreen_ ? defaultScreen_.data() : QGuiApplication::primaryScreen();
        if (screen) {
            const QRect area = screen->availableGeometry();
            move(area.left() + (area.width() - width()) / 2,
                 area.bottom() - height() - 65);
        }
    }
    show();
    raise();
}

void SubtitleOverlay::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = true;
        dragOffset_ = event->globalPosition().toPoint() - frameGeometry().topLeft();
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void SubtitleOverlay::mouseMoveEvent(QMouseEvent *event) {
    if (dragging_ && (event->buttons() & Qt::LeftButton)) {
        const QPoint position = event->globalPosition().toPoint() - dragOffset_;
        move(position);
        userPositioned_ = true;
        QSettings settings;
        settings.setValue("subtitle/position", position);
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void SubtitleOverlay::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = false;
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}
