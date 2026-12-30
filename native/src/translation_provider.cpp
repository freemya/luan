#include "translation_provider.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

QString MyMemoryTranslationProvider::name() const {
    return QStringLiteral("MyMemory");
}

QNetworkRequest MyMemoryTranslationProvider::buildRequest(const QString &sourceText, const QString &sourceLanguage) const {
    QUrl url(QStringLiteral("https://api.mymemory.translated.net/get"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("q"), sourceText.left(450));
    QString language = QStringLiteral("en");
    if (sourceLanguage == QStringLiteral("zh-Hant")) language = QStringLiteral("zh-TW");\n    else if (sourceLanguage == QStringLiteral("ja-JP")) language = QStringLiteral("ja");
    else if (sourceLanguage == QStringLiteral("ko-KR")) language = QStringLiteral("ko");
    else if (sourceLanguage == QStringLiteral("fr-FR")) language = QStringLiteral("fr");
    else if (sourceLanguage == QStringLiteral("de-DE")) language = QStringLiteral("de");
    else if (sourceLanguage == QStringLiteral("es-ES")) language = QStringLiteral("es");
    query.addQueryItem(QStringLiteral("langpair"), language + QStringLiteral("|zh-CN"));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "LuanGameTranslator/1.0");
    return request;
}

QString MyMemoryTranslationProvider::parseResponse(const QByteArray &payload, QString *error) const {
    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) *error = QStringLiteral("翻译服务返回了无效 JSON：") + parseError.errorString();
        return {};
    }
    const QJsonObject root = document.object();
    const QString translated = root.value(QStringLiteral("responseData"))
        .toObject().value(QStringLiteral("translatedText")).toString();
    if (translated.trimmed().isEmpty()) {
        if (error) *error = root.value(QStringLiteral("responseDetails")).toString(
            QStringLiteral("翻译服务没有返回译文。"));
        return {};
    }
    if (error) error->clear();
    return translated;
}
