#pragma once

#include <QDateTime>
#include <QSet>
#include <QThread>
#include <QString>

#include <atomic>
#include <windows.h>

struct RuntimeEvent {
    QDateTime time;
    quint32 pid = 0;
    QString kind;
    QString detail;
};

// Reads configured Sysmon Operational events and scopes them to the selected
// game process tree. It does not claim to be a kernel-level audit driver.
class RuntimeMonitor final : public QThread {
    Q_OBJECT
public:
    explicit RuntimeMonitor(QObject *parent = nullptr);
    ~RuntimeMonitor() override;

    void startForProcess(quint32 rootPid);
    void requestStop();
    void terminateProcessTree() const;

signals:
    void eventCaptured(const RuntimeEvent &event);
    void monitorStatus(const QString &message);
    void processTreeFinished();

protected:
    void run() override;

private:
    void refreshProcessTree();
    void pollSysmon();
    bool isTracked(quint32 pid) const;

    std::atomic_bool stopRequested_{false};
    quint32 rootPid_ = 0;
    QDateTime sessionStartedAt_;
    QSet<quint32> trackedPids_;\n    QSet<quint32> livePids_;
    QSet<quint64> seenRecordIds_;
    quint64 lastRecordId_ = 0;
    bool sysmonUnavailableReported_ = false;
};
