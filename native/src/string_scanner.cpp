#include "string_scanner.h"

#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <QDir>
#include <QThread>
#include <QElapsedTimer>
#include <QChar>

#include <algorithm>
#include <string>
#include <vector>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace {
bool isPrintableText(const QString &value) {
    if (value.size() < 4) return false;
    int visible = 0;
    for (QChar ch : value) {
        if (!ch.isPrint() && !ch.isSpace()) return false;
        if (!ch.isSpace()) ++visible;
    }
    return visible >= 4;
}

QString decodeGbk(const std::string &bytes) {
#ifdef Q_OS_WIN
    if (bytes.empty()) return {};
    const int length = MultiByteToWideChar(936, 0, bytes.data(),
                                           static_cast<int>(bytes.size()), nullptr, 0);
    if (length <= 0) return {};
    std::wstring wide(static_cast<size_t>(length), L'\0');
    if (MultiByteToWideChar(936, 0, bytes.data(), static_cast<int>(bytes.size()),
                            wide.data(), length) <= 0) return {};
    return QString::fromWCharArray(wide.data(), length);
#else
    return QString::fromLocal8Bit(bytes.data(), static_cast<qsizetype>(bytes.size()));
#endif
}

int cjkCharacterCount(const QString &value) {
    int count = 0;
    for (QChar ch : value) {
        const ushort u = ch.unicode();
        if ((u >= 0x3400 && u <= 0x9fff) || (u >= 0xf900 && u <= 0xfaff) ||
            (u >= 0x3040 && u <= 0x30ff) || (u >= 0xac00 && u <= 0xd7af))
            ++count;
    }
    return count;
}

bool hasReplacement(const QString &value) {
    return value.contains(QChar::ReplacementCharacter);
}
}

StringScanResult StringScanner::scanFile(const QString &sourcePath,
                                         const QString &databasePath,
                                         const std::atomic_bool &cancel,
                                         ProgressCallback progress) {
    StringScanResult result;
    QFile file(sourcePath);
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = QStringLiteral("无法打开文件：") + file.errorString();
        return result;
    }
    result.totalBytes = file.size();
    const QFileInfo info(sourcePath);
    QDir().mkpath(QFileInfo(databasePath).absolutePath());

    const QString connection = QStringLiteral("string_scan_%1").arg(
        reinterpret_cast<quintptr>(QThread::currentThreadId()));
    {
        QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
        db.setDatabaseName(databasePath);
        if (!db.open()) {
            result.error = QStringLiteral("无法打开字符串数据库：") + db.lastError().text();
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(connection);
            return result;
        }
        QSqlQuery setup(db);
        setup.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
        setup.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
        setup.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS scan_results (id INTEGER PRIMARY KEY AUTOINCREMENT, source TEXT NOT NULL, value TEXT NOT NULL)"));
        bool hasOffset = false, hasEncoding = false;
        if (setup.exec(QStringLiteral("PRAGMA table_info(scan_results)"))) {
            while (setup.next()) {
                const QString name = setup.value(1).toString();
                if (name == QStringLiteral("offset")) hasOffset = true;
                if (name == QStringLiteral("encoding")) hasEncoding = true;
            }
        }
        if (!hasOffset) setup.exec(QStringLiteral("ALTER TABLE scan_results ADD COLUMN offset INTEGER NOT NULL DEFAULT 0"));
        if (!hasEncoding) setup.exec(QStringLiteral("ALTER TABLE scan_results ADD COLUMN encoding TEXT NOT NULL DEFAULT 'ASCII'"));
        setup.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_scan_value ON scan_results(value)"));
        setup.exec(QStringLiteral("DELETE FROM scan_results WHERE id NOT IN (SELECT MIN(id) FROM scan_results GROUP BY source,offset,encoding,value)"));
        setup.exec(QStringLiteral("CREATE UNIQUE INDEX IF NOT EXISTS idx_scan_dedupe ON scan_results(source,offset,encoding,value)"));

        QSqlQuery insert(db);
        insert.prepare(QStringLiteral("INSERT OR IGNORE INTO scan_results(source,value,offset,encoding) VALUES(?,?,?,?)"));
        if (!db.transaction()) {
            result.error = QStringLiteral("无法启动扫描数据库事务：") + db.lastError().text();
            db.close();
            db = QSqlDatabase();
            QSqlDatabase::removeDatabase(connection);
            return result;
        }

        const QString storedSource = info.absoluteFilePath();
        auto save = [&](const QString &text, qint64 offset, const QString &encoding) {
            if (!isPrintableText(text)) return;
            insert.bindValue(0, storedSource);
            insert.bindValue(1, text);
            insert.bindValue(2, offset);
            insert.bindValue(3, encoding);
            if (insert.exec() && insert.numRowsAffected() > 0) ++result.count;
            insert.finish();
        };

        std::string byteRun;
        qint64 byteRunStart = 0;
        std::u16string wideRun;
        qint64 wideRunStart = 0;
        bool wideRunHasAscii = false;
        auto flushByte = [&]() {
            if (byteRun.size() >= 4) {
                const bool ascii = std::all_of(byteRun.begin(), byteRun.end(),
                    [](unsigned char c) { return c >= 0x20 && c <= 0x7e; });
                if (ascii) {
                    save(QString::fromLatin1(byteRun.data(), static_cast<qsizetype>(byteRun.size())),
                         byteRunStart, QStringLiteral("ASCII"));
                } else {
                    const QString utf8 = QString::fromUtf8(byteRun.data(), static_cast<qsizetype>(byteRun.size()));
                    const bool utf8Valid = !hasReplacement(utf8) && isPrintableText(utf8);
                    const QString gbk = decodeGbk(byteRun);
                    const bool gbkValid = !hasReplacement(gbk) && isPrintableText(gbk);
                    if (utf8Valid && gbkValid && utf8 != gbk) {
                        if (cjkCharacterCount(gbk) > cjkCharacterCount(utf8))
                            save(gbk, byteRunStart, QStringLiteral("GBK"));
                        else
                            save(utf8, byteRunStart, QStringLiteral("UTF-8"));
                    } else if (utf8Valid) {
                        save(utf8, byteRunStart, QStringLiteral("UTF-8"));
                    } else if (gbkValid) {
                        save(gbk, byteRunStart, QStringLiteral("GBK"));
                    }
                }
            }
            byteRun.clear();
        };
        auto flushWide = [&]() {
            if (wideRun.size() >= 4) {
                const QString decoded = QString::fromUtf16(
                    reinterpret_cast<const char16_t *>(wideRun.data()),
                    static_cast<qsizetype>(wideRun.size()));
                save(decoded, wideRunStart, QStringLiteral("UTF-16LE"));
            }
            wideRun.clear();
            wideRunHasAscii = false;
        };

        QElapsedTimer progressClock;
        progressClock.start();
        constexpr qint64 chunkSize = 1024 * 1024;
        QByteArray buffer;
        buffer.resize(static_cast<qsizetype>(chunkSize));
        while (!file.atEnd()) {
            if (cancel.load()) {
                result.cancelled = true;
                break;
            }
            const qint64 chunkStart = result.bytesRead;
            const qint64 read = file.read(buffer.data(), buffer.size());
            if (read < 0) {
                result.error = QStringLiteral("读取文件失败：") + file.errorString();
                break;
            }
            if (read == 0) break;
            result.bytesRead += read;

            for (qint64 i = 0; i < read; ++i) {
                const unsigned char c = static_cast<unsigned char>(buffer.at(static_cast<qsizetype>(i)));
                const qint64 absolute = chunkStart + i;
                if ((c >= 0x20 && c <= 0x7e) || c >= 0x80) {
                    if (byteRun.size() >= 65536) flushByte();
                    if (byteRun.empty()) byteRunStart = absolute;
                    byteRun.push_back(static_cast<char>(c));
                } else {
                    flushByte();
                }
            }

            // UTF-16LE is scanned on code-unit boundaries; 1 MiB chunks preserve alignment.
            for (qint64 i = 0; i + 1 < read; i += 2) {
                const quint16 code = static_cast<quint16>(
                    static_cast<unsigned char>(buffer.at(static_cast<qsizetype>(i))) |
                    (static_cast<quint16>(static_cast<unsigned char>(buffer.at(static_cast<qsizetype>(i + 1)))) << 8));
                const QChar ch(code);
                const bool asciiUnit = code >= 0x20 && code <= 0x7e;
                if (asciiUnit && !wideRun.empty() && !wideRunHasAscii) flushWide();
                if (ch.isPrint() || ch.isSpace()) {
                    if (wideRun.size() >= 65536) flushWide();
                    if (wideRun.empty()) wideRunStart = chunkStart + i;
                    wideRun.push_back(static_cast<char16_t>(code));
                    if (asciiUnit) wideRunHasAscii = true;
                } else {
                    flushWide();
                }
            }
            if (progress && (progressClock.elapsed() >= 150 || result.bytesRead >= result.totalBytes)) { progress(result.bytesRead, result.totalBytes, result.count); progressClock.restart(); }
        }
        flushByte();
        flushWide();
        if (progress) progress(result.bytesRead, result.totalBytes, result.count);

        if (!result.error.isEmpty()) db.rollback();
        else if (!db.commit()) result.error = QStringLiteral("提交扫描结果失败：") + db.lastError().text();
        db.close();
        db = QSqlDatabase();
    }
    QSqlDatabase::removeDatabase(connection);
    return result;
}
