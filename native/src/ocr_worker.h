#pragma once

#include <QObject>
#include <QImage>
#include <QString>
#include <memory>

class OcrWorker final : public QObject {
    Q_OBJECT
public:
    explicit OcrWorker(QObject *parent = nullptr);
    ~OcrWorker() override;

public slots:
    void recognize(const QImage &image);
    void setLanguage(const QString &languageTag);

signals:
    void recognized(const QString &text);
    void failed(const QString &message);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
