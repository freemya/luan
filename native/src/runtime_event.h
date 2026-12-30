#pragma once

#include <QDateTime>
#include <QString>

struct RuntimeEvent {
    QDateTime time;
    quint32 pid = 0;
    QString processName;
    QString kind;
    QString detail;
};
