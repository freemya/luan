#pragma once

#include <QDateTime>
#include <QHash>
#include <QString>

struct ParsedSysmonEvent {
    quint64 recordId = 0;
    quint32 eventId = 0;
    quint32 pid = 0;
    quint32 ppid = 0;
    quint32 targetPid = 0;
    QDateTime time;
    QHash<QString, QString> data;
};

class SysmonEventParser final {
public:
    static ParsedSysmonEvent parse(const QString &xml);
    static QString kind(quint32 eventId);
    static QString detail(const ParsedSysmonEvent &event);
};
