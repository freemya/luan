#pragma once

#include <QWidget>
#include <QRect>

class RegionSelector final : public QWidget {
    Q_OBJECT
public:
    explicit RegionSelector(QWidget *parent = nullptr);

signals:
    void regionSelected(const QRect &globalRect);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QPoint startGlobal_;
    QPoint currentGlobal_;
    bool dragging_ = false;
};
