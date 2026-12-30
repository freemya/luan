#include "string_scanner.h"
#include "translation_provider.h"
#include <QUrlQuery>

#include <QCoreApplication>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QTemporaryDir>
#include <QDebug>
#include <QSet>

#include <atomic>
#include <string>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return 10;

    const QString source = temp.filePath(QStringLiteral("encoding-fixture.bin"));
    const QString database = temp.filePath(QStringLiteral("strings.sqlite"));
    QByteArray payload;
    payload.append("ASCII_TEST_STRING\n");
    payload.append(QStringLiteral("UTF8_中文测试").toUtf8());
    payload.append('\n');

    // Align UTF-16LE code units to an even file offset.
    if ((payload.size() & 1) != 0) payload.append('\0');
    const QString utf16 = QStringLiteral("UTF16_中文测试");
    for (QChar ch : utf16) {
        const ushort unit = ch.unicode();
        payload.append(static_cast<char>(unit & 0xff));
        payload.append(static_cast<char>((unit >> 8) & 0xff));
    }
    payload.append(char(0));
    payload.append(char(0));
    payload.append('\n');

#ifdef Q_OS_WIN
    const std::wstring gbkWide = L"GBK_中文测试";
    const int gbkLength = WideCharToMultiByte(936, 0, gbkWide.data(),
        static_cast<int>(gbkWide.size()), nullptr, 0, nullptr, nullptr);
    if (gbkLength <= 0) return 11;
    QByteArray gbk(gbkLength, '\0');
    if (WideCharToMultiByte(936, 0, gbkWide.data(), static_cast<int>(gbkWide.size()),
        gbk.data(), gbkLength, nullptr, nullptr) != gbkLength) return 12;
    payload.append(gbk);
    payload.append('\n');
#endif

    QFile file(source);
    if (!file.open(QIODevice::WriteOnly) || file.write(payload) != payload.size()) return 13;
    file.close();

    std::atomic_bool cancel{false};
    const StringScanResult scan = StringScanner::scanFile(source, database, cancel);
    if (!scan.error.isEmpty()) {
        qCritical() << "scanner error:" << scan.error;
        return 14;
    }

    const QString connection = QStringLiteral("scanner_smoke_verify");
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(database);
        if (!db.open()) { qCritical() << "SQLite open failed:" << db.lastError().text(); return 15; }
        QSqlQuery query(db);
        if (!query.exec(QStringLiteral("SELECT value,encoding FROM scan_results"))) { qCritical() << "SQLite query failed:" << query.lastError().text(); return 16; }
        QSet<QString> found;
        while (query.next()) {
            const QString row = query.value(0).toString() + QLatin1Char('|') + query.value(1).toString();
            found.insert(row);
            qInfo().noquote() << "Found:" << row;
        }
        if (!found.contains(QStringLiteral("ASCII_TEST_STRING|ASCII"))) { qCritical() << "ASCII fixture missing"; return 17; }
        if (!found.contains(QStringLiteral("UTF8_中文测试|UTF-8"))) { qCritical() << "UTF-8 fixture missing"; return 18; }
        if (!found.contains(QStringLiteral("UTF16_中文测试|UTF-16LE"))) { qCritical() << "UTF-16LE fixture missing"; return 19; }
#ifdef Q_OS_WIN
        if (!found.contains(QStringLiteral("GBK_中文测试|GBK"))) { qCritical() << "GBK fixture missing"; return 20; }
#endif
        db.close();
    }
    QSqlDatabase::removeDatabase(connection);
    MyMemoryTranslationProvider provider;
    const QNetworkRequest request = provider.buildRequest(QStringLiteral("こんにちは"), QStringLiteral("ja-JP"));
    const QUrlQuery requestQuery(request.url());
    if (requestQuery.queryItemValue(QStringLiteral("langpair")) != QStringLiteral("ja|zh-CN")) {
        qCritical() << "Japanese translation language pair mismatch";
        return 21;
    }
    QString providerError;
    const QString translated = provider.parseResponse(
        QByteArray(R"({"responseData":{"translatedText":"你好"}})"), &providerError);
    if (translated != QStringLiteral("你好") || !providerError.isEmpty()) {
        qCritical() << "Translation provider JSON parsing failed:" << providerError;
        return 22;
    }
    qInfo() << "Scanner and translation-provider smoke tests passed; inserted rows:" << scan.count;
    return 0;
}
