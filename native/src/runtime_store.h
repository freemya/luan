#pragma once

#include "runtime_event.h"

#include <QQueue>
#include <QList>
#include <QStringList>

struct PageResult {
    QStringList rows;
    QList<QStringList> cells;
    qint64 total = 0;
    QString error;
};

class RuntimeStore final {
public:
    static PageResult loadPage(const QString &databasePath, bool runtimeEvents,
                               const QString &keyword, int page, int pageSize = 200);
    static bool appendLifecycleEvent(const QString &databasePath, qint64 pid,
                                     const QString &processName, const QString &details);
    static int appendEvents(const QString &databasePath, QQueue<RuntimeEvent> &pendingEvents);
    static QString exportCsv(const QString &databasePath, const QString &outputPath);
};
