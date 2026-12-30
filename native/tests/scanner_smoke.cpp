#include "string_scanner.h"
#include "translation_provider.h"
#include "runtime_store.h"
#include "sysmon_event_parser.h"
#include <QUrlQuery>
#include <QSslSocket>

#include <QCoreApplication>
#include <QFile>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QTemporaryDir>
#include <QDebug>
#include <QSet>
#include <QDateTime>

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
    if (!QSslSocket::supportsSsl()) {
        qCritical() << "No usable Qt TLS backend; online translation would fail";
        return 29;
    }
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
    const QString sysmonXml = QString::fromUtf8(R"xml(
<Event>
  <System>
    <EventID>3</EventID>
    <EventRecordID>77</EventRecordID>
    <TimeCreated SystemTime="2026-12-30T12:34:56.789Z"/>
  </System>
  <EventData>
    <Data Name="ProcessId">0x10E1</Data>
    <Data Name="Image">C:\Games\sample-game.exe</Data>
    <Data Name="DestinationIp">203.0.113.5</Data>
    <Data Name="DestinationPort">443</Data>
    <Data Name="Protocol">tcp</Data>
  </EventData>
</Event>)xml");
    const ParsedSysmonEvent parsedSysmon = SysmonEventParser::parse(sysmonXml);
    if (parsedSysmon.eventId != 3 || parsedSysmon.recordId != 77 || parsedSysmon.pid != 4321 ||
        !parsedSysmon.time.isValid() || SysmonEventParser::kind(parsedSysmon.eventId) != QStringLiteral("网络连接") ||
        !SysmonEventParser::detail(parsedSysmon).contains(QStringLiteral("203.0.113.5"))) {
        qCritical() << "Sysmon XML parser smoke test failed";
        return 31;
    }
    RuntimeEvent event;
    event.time = QDateTime::currentDateTimeUtc();
    event.pid = 4321;
    event.processName = QStringLiteral("sample-game.exe");
    event.kind = QStringLiteral("网络连接");
    event.detail = QStringLiteral("127.0.0.1:443");
    QQueue<RuntimeEvent> pendingEvents;
    pendingEvents.enqueue(event);
    if (RuntimeStore::appendEvents(database, pendingEvents) != 1 || !pendingEvents.isEmpty()) {
        qCritical() << "Runtime event storage smoke test failed";
        return 23;
    }
    if (!RuntimeStore::appendLifecycleEvent(database, 4321, QStringLiteral("sample-game.exe"), QStringLiteral("game started"))) {
        qCritical() << "Runtime lifecycle event storage failed";
        return 27;
    }
    const PageResult stringPage = RuntimeStore::loadPage(database, false, QStringLiteral("UTF8"), 0);
    if (!stringPage.error.isEmpty() || stringPage.total < 1) {
        qCritical() << "String result paging smoke test failed:" << stringPage.error;
        return 28;
    }
    bool offsetOk = false;
    if (!stringPage.cells.isEmpty()) stringPage.cells.first().value(2).toULongLong(&offsetOk);
    if (stringPage.cells.isEmpty() || stringPage.cells.first().size() != 4 || !offsetOk ||
        stringPage.cells.first().value(1) != QStringLiteral("UTF-8") ||
        stringPage.cells.first().value(3) != source) {
        qCritical() << "Scanner metadata paging failed";
        return 32;
    }
    const PageResult runtimePage = RuntimeStore::loadPage(database, true, QStringLiteral("4321"), 0);
    if (!runtimePage.error.isEmpty() || runtimePage.total < 1 || runtimePage.rows.isEmpty()) {
        qCritical() << "Runtime event paging smoke test failed:" << runtimePage.error;
        return 24;
    }
    bool processNameFound = false;
    for (const QString &row : runtimePage.rows)
        if (row.contains(QStringLiteral("sample-game.exe"))) processNameFound = true;
    if (!processNameFound) {
        qCritical() << "Runtime process image name was not persisted";
        return 30;
    }
    const QString csvPath = temp.filePath(QStringLiteral("runtime-export.csv"));
    const QString exportError = RuntimeStore::exportCsv(database, csvPath);
    if (!exportError.isEmpty()) {
        qCritical() << "Runtime CSV export failed:" << exportError;
        return 25;
    }
    QFile csvFile(csvPath);
    if (!csvFile.open(QIODevice::ReadOnly) ||
        !QString::fromUtf8(csvFile.readAll()).contains(QStringLiteral("网络连接"))) {
        qCritical() << "Runtime CSV content verification failed";
        return 26;
    }
    qInfo() << "Scanner, translation provider, and runtime-store smoke tests passed; inserted rows:" << scan.count;
    return 0;
}
