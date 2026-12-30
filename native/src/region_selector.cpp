#include "region_selector.h"

#include <QGuiApplication>
#include <QScreen>
#include <QPainter>
#include <QMouseEvent>
#include <QKeyEvent>

RegionSelector::RegionSelector(QWidget *parent) : QWidget(parent) {
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setCursor(Qt::CrossCursor);
    if (QScreen *screen = QGuiApplication::primaryScreen())
        setGeometry(screen->virtualGeometry());
    setFocusPolicy(Qt::StrongFocus);
}

void RegionSelector::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.fillRect(rect(), QColor(0, 0, 0, 115));
    if (dragging_) {
        const QRect selection(startGlobal_ - geometry().topLeft(),
                              currentGlobal_ - geometry().topLeft());
        painter.setPen(QPen(QColor(67, 220, 135), 3));
        painter.setBrush(QColor(67, 220, 135, 35));
        painter.drawRect(selection.normalized());
    }
    painter.setPen(Qt::white);
    painter.drawText(QRect(24, 20, width() - 48, 50), Qt::AlignLeft | Qt::AlignVCenter,
        QStringLiteral("拖动鼠标框选游戏文字区域，松开完成；按 Esc 取消"));
}

void RegionSelector::mousePressEvent(QMouseEvent *event) {
    if (event->button() != Qt::LeftButton) return;
    startGlobal_ = event->globalPosition().toPoint();
    currentGlobal_ = startGlobal_;
    dragging_ = true;
    update();
}

void RegionSelector::mouseMoveEvent(QMouseEvent *event) {
    if (!dragging_) return;
    currentGlobal_ = event->globalPosition().toPoint();
    update();
}

void RegionSelector::mouseReleaseEvent(QMouseEvent *event) {
    if (!dragging_ || event->button() != Qt::LeftButton) return;
    currentGlobal_ = event->globalPosition().toPoint();
    dragging_ = false;
    const QRect selected(startGlobal_, currentGlobal_);
    const QRect normalized = selected.normalized();
    if (normalized.width() >= 20 && normalized.height() >= 12)
        emit regionSelected(normalized);
    close();
}

void RegionSelector::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        close();
        return;
    }
    QWidget::keyPressEvent(event);
}
