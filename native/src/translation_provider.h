#pragma once

#include <QByteArray>
#include <QNetworkRequest>
#include <QString>

class ITranslationProvider {
public:
    virtual ~ITranslationProvider() = default;
    virtual QString name() const = 0;
    virtual QNetworkRequest buildRequest(const QString &sourceText, const QString &sourceLanguage) const = 0;
    virtual QString parseResponse(const QByteArray &payload, QString *error) const = 0;
};

class MyMemoryTranslationProvider final : public ITranslationProvider {
public:
    QString name() const override;
    QNetworkRequest buildRequest(const QString &sourceText, const QString &sourceLanguage) const override;
    QString parseResponse(const QByteArray &payload, QString *error) const override;
};
