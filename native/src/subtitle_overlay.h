#pragma once

#include <QWidget>
#include <QString>
#include <QPoint>
#include <QPointer>

class QLabel;
class QMouseEvent;
class QScreen;

class SubtitleOverlay final : public QWidget {
    Q_OBJECT
public:
    explicit SubtitleOverlay(QWidget *parent = nullptr);
    void setSubtitle(const QString &original, const QString &translated, bool showOriginal);
    void setOpacity(qreal opacity);
    void setFontSize(int points);
    void setDefaultScreen(QScreen *screen);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    QLabel *label_ = nullptr;
    qreal opacity_ = 0.90;
    int fontSize_ = 19;
    QPoint dragOffset_;
    bool dragging_ = false;
    bool userPositioned_ = false;
    QPointer<QScreen> defaultScreen_;
};
