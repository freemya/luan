#include "subtitle_overlay.h"

#include <QLabel>
#include <QVBoxLayout>
#include <QGuiApplication>
#include <QScreen>
#include <QFont>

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
    QFont font(QStringLiteral("Microsoft YaHei UI"), 19, QFont::DemiBold);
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

void SubtitleOverlay::setSubtitle(const QString &original, const QString &translated, bool showOriginal) {
    label_->setText(showOriginal ? original + QLatin1Char('\n') + translated : translated);
    adjustSize();
    if (QScreen *screen = QGuiApplication::primaryScreen()) {
        const QRect area = screen->availableGeometry();
        move(area.left() + (area.width() - width()) / 2,
             area.bottom() - height() - 65);
    }
    show();
    raise();
}
