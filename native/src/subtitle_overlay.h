#pragma once

#include <QWidget>
#include <QString>

class QLabel;

class SubtitleOverlay final : public QWidget {
    Q_OBJECT
public:
    explicit SubtitleOverlay(QWidget *parent = nullptr);
    void setSubtitle(const QString &original, const QString &translated, bool showOriginal);
    void setOpacity(qreal opacity);
    void setFontSize(int points);

private:
    QLabel *label_ = nullptr;
    qreal opacity_ = 0.90;
};
