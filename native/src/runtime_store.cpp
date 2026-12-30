#include "runtime_store.h"

#include <QDateTime>
#include <QFileInfo>
#include <QSaveFile>
#include <QTextStream>
#include <QStringConverter>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QSqlError>
#include <QThread>
#include <QByteArray>

namespace {
bool openDatabase(QSqlDatabase &db, const QString &path, const QString &connection) {
    db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    db.setDatabaseName(path);
    if (!db.open()) return false;

    QSqlQuery query(db);
    query.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    query.exec(QStringLiteral("PRAGMA synchronous=NORMAL"));
    query.exec(QStringLiteral("PRAGMA busy_timeout=5000"));
    query.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS scan_results (id INTEGER PRIMARY KEY AUTOINCREMENT, source TEXT NOT NULL, value TEXT NOT NULL)"));
    bool hasOffset = false;
    bool hasEncoding = false;
    if (query.exec(QStringLiteral("PRAGMA table_info(scan_results)"))) {
        while (query.next()) {
            const QString name = query.value(1).toString();
            if (name == QStringLiteral("offset")) hasOffset = true;
            if (name == QStringLiteral("encoding")) hasEncoding = true;
        }
    }
    if (!hasOffset) query.exec(QStringLiteral("ALTER TABLE scan_results ADD COLUMN offset INTEGER NOT NULL DEFAULT 0"));
    if (!hasEncoding) query.exec(QStringLiteral("ALTER TABLE scan_results ADD COLUMN encoding TEXT NOT NULL DEFAULT 'ASCII'"));
    query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_scan_value ON scan_results(value)"));
    query.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS runtime_events (id INTEGER PRIMARY KEY AUTOINCREMENT, time TEXT, process TEXT, details TEXT, pid INTEGER NOT NULL DEFAULT 0, kind TEXT NOT NULL DEFAULT '生命周期')"));

    bool hasPid = false;
    bool hasKind = false;
    if (query.exec(QStringLiteral("PRAGMA table_info(runtime_events)"))) {
        while (query.next()) {
            const QString name = query.value(1).toString();
            if (name == QStringLiteral("pid")) hasPid = true;
            if (name == QStringLiteral("kind")) hasKind = true;
        }
    }
    if (!hasPid) query.exec(QStringLiteral("ALTER TABLE runtime_events ADD COLUMN pid INTEGER NOT NULL DEFAULT 0"));
    if (!hasKind) query.exec(QStringLiteral("ALTER TABLE runtime_events ADD COLUMN kind TEXT NOT NULL DEFAULT '生命周期'"));
    query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_runtime_pid ON runtime_events(pid)"));
    query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_runtime_kind ON runtime_events(kind)"));
    query.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS idx_runtime_details ON runtime_events(details)"));
    return true;
}

QString csvField(const QString &value) {
    QString escaped = value;
    escaped.replace(QChar(0x22), QString(2, QChar(0x22)));
    return QString(1, QChar(0x22)) + escaped + QString(1, QChar(0x22));
}

void closeDatabase(QSqlDatabase &db, const QString &connection) {
    db.close();
    db = QSqlDatabase();
    QSqlDatabase::removeDatabase(connection);
}
}

PageResult RuntimeStore::loadPage(const QString &databasePath, bool runtimeEvents,
                                  const QString &keyword, int page, int pageSize) {
    PageResult result;
    const QString connection = QStringLiteral("page_worker_%1").arg(
        reinterpret_cast<quintptr>(QThread::currentThreadId()));
    QSqlDatabase db;
    if (!openDatabase(db, databasePath, connection)) {
        result.error = db.lastError().text();
        closeDatabase(db, connection);
        return result;
    }

    const QString table = runtimeEvents ? QStringLiteral("runtime_events") : QStringLiteral("scan_results");
    const QString where = runtimeEvents
        ? QStringLiteral("(details LIKE ? OR process LIKE ? OR CAST(pid AS TEXT) LIKE ? OR kind LIKE ?)")
        : QStringLiteral("(value LIKE ? OR source LIKE ? OR encoding LIKE ? OR CAST(offset AS TEXT) LIKE ?)");
    const QString select = runtimeEvents
        ? QStringLiteral("time || ' | PID ' || pid || ' | ' || kind || ' | ' || process || ' | ' || details")
        : QStringLiteral("value, encoding, CAST(offset AS TEXT), source");
    const QString pattern = QStringLiteral("%") + keyword + QStringLiteral("%");

    {
        QSqlQuery count(db);
        count.prepare(QStringLiteral("SELECT COUNT(*) FROM ") + table + QStringLiteral(" WHERE ") + where);
        count.addBindValue(pattern);
        count.addBindValue(pattern);
        count.addBindValue(pattern);
        count.addBindValue(pattern);
        if (runtimeEvents) count.addBindValue(pattern);
        if (!count.exec() || !count.next()) result.error = count.lastError().text();
        else result.total = count.value(0).toLongLong();
    }

    if (result.error.isEmpty()) {
        QSqlQuery query(db);
        query.prepare(QStringLiteral("SELECT ") + select + QStringLiteral(" FROM ") + table +
                      QStringLiteral(" WHERE ") + where + QStringLiteral(" ORDER BY id DESC LIMIT ? OFFSET ?"));
        query.addBindValue(pattern);
        query.addBindValue(pattern);
        query.addBindValue(pattern);
        query.addBindValue(pattern);
        if (runtimeEvents) query.addBindValue(pattern);
        query.addBindValue(pageSize);
        query.addBindValue(page * pageSize);
        if (!query.exec()) result.error = query.lastError().text();
        else if (runtimeEvents) {
            while (query.next()) result.rows << query.value(0).toString();
        } else {
            while (query.next()) {
                QStringList cells;
                for (int column = 0; column < 4; ++column) cells << query.value(column).toString();
                result.rows << cells.value(0);
                result.cells << cells;
            }
        }
    }

    closeDatabase(db, connection);
    return result;
}

bool RuntimeStore::appendLifecycleEvent(const QString &databasePath, qint64 pid,
                                        const QString &processName, const QString &details) {
    const QString connection = QStringLiteral("runtime_lifecycle_%1").arg(
        reinterpret_cast<quintptr>(QThread::currentThreadId()));
    QSqlDatabase db;
    if (!openDatabase(db, databasePath, connection)) {
        closeDatabase(db, connection);
        return false;
    }
    bool success = false;
    {
        QSqlQuery query(db);
        query.prepare(QStringLiteral("INSERT INTO runtime_events(time,process,details,pid,kind) VALUES(?,?,?,?,?)"));
        query.addBindValue(QDateTime::currentDateTime().toString(Qt::ISODate));
        query.addBindValue(processName);
        query.addBindValue(details);
        query.addBindValue(pid);
        query.addBindValue(QStringLiteral("生命周期"));
        success = query.exec();
    }
    closeDatabase(db, connection);
    return success;
}

int RuntimeStore::appendEvents(const QString &databasePath, QQueue<RuntimeEvent> &pendingEvents) {
    if (pendingEvents.isEmpty()) return 0;
    const QString connection = QStringLiteral("runtime_batch_%1").arg(
        reinterpret_cast<quintptr>(QThread::currentThreadId()));
    QSqlDatabase db;
    if (!openDatabase(db, databasePath, connection)) {
        closeDatabase(db, connection);
        return 0;
    }

    int written = 0;
    bool transactionStarted = false;
    bool committed = false;
    QQueue<RuntimeEvent> failed;
    QQueue<RuntimeEvent> processedEvents;
    {
        QSqlQuery begin(db);
        transactionStarted = begin.exec(QStringLiteral("BEGIN IMMEDIATE"));
        if (transactionStarted) {
            QSqlQuery query(db);
            if (query.prepare(QStringLiteral("INSERT INTO runtime_events(time,process,details,pid,kind) VALUES(?,?,?,?,?)"))) {
                int processed = 0;
                while (!pendingEvents.isEmpty() && processed < 500) {
                    const RuntimeEvent event = pendingEvents.dequeue();
                    processedEvents.enqueue(event);
                    query.addBindValue(event.time.toString(Qt::ISODateWithMs));
                    query.addBindValue(event.processName.isEmpty() ? QStringLiteral("PID %1").arg(event.pid) : event.processName);
                    query.addBindValue(QStringLiteral("[%1] %2").arg(event.kind, event.detail));
                    query.addBindValue(event.pid);
                    query.addBindValue(event.kind);
                    if (query.exec()) ++written;
                    else failed.enqueue(event);
                    query.finish();
                    ++processed;
                }
                QSqlQuery commit(db);
                committed = commit.exec(QStringLiteral("COMMIT"));
            }
        }
    }

    if (transactionStarted && !committed) {
        QSqlQuery rollback(db);
        rollback.exec(QStringLiteral("ROLLBACK"));
        written = 0;
        while (!processedEvents.isEmpty()) pendingEvents.prepend(processedEvents.takeLast());
    } else {
        while (!failed.isEmpty()) pendingEvents.prepend(failed.takeLast());
    }
    closeDatabase(db, connection);
    return written;
}

QString RuntimeStore::exportCsv(const QString &databasePath, const QString &outputPath) {
    const QString connection = QStringLiteral("runtime_export_%1").arg(
        reinterpret_cast<quintptr>(QThread::currentThreadId()));
    QSqlDatabase db;
    if (!openDatabase(db, databasePath, connection)) {
        const QString error = db.lastError().text();
        closeDatabase(db, connection);
        return error;
    }

    QSaveFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly)) {
        const QString error = file.errorString();
        closeDatabase(db, connection);
        return error;
    }

    file.write(QByteArray::fromHex("efbbbf"));
    QTextStream stream(&file);
    stream.setEncoding(QStringConverter::Utf8);
    stream << QStringLiteral("时间,PID,事件类型,进程,详情\n");
    QString error;
    {
        QSqlQuery query(db);
        if (!query.exec(QStringLiteral("SELECT time,pid,kind,process,details FROM runtime_events ORDER BY id"))) {
            error = query.lastError().text();
        } else {
            while (query.next()) {
                stream << csvField(query.value(0).toString()) << ','
                       << csvField(query.value(1).toString()) << ','
                       << csvField(query.value(2).toString()) << ','
                       << csvField(query.value(3).toString()) << ','
                       << csvField(query.value(4).toString()) << '\n';
            }
        }
    }
    stream.flush();
    if (error.isEmpty() && stream.status() != QTextStream::Ok)
        error = QStringLiteral("写入 CSV 文件失败。");
    if (error.isEmpty() && !file.commit()) error = file.errorString();
    if (!error.isEmpty()) file.cancelWriting();

    closeDatabase(db, connection);
    return error;
}
