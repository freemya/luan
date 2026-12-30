#include "runtime_monitor.h"
#include "sysmon_event_parser.h"

#include <QVector>
#include <QThread>

#include <tlhelp32.h>
#include <winevt.h>

#include <algorithm>
#include <utility>
#include <QSet>

#pragma comment(lib, "wevtapi.lib")

namespace {
constexpr wchar_t kSysmonChannel[] = L"Microsoft-Windows-Sysmon/Operational";
constexpr wchar_t kQuery[] =
    L"*[System[(EventID=1 or EventID=2 or EventID=3 or EventID=5 or EventID=7 or EventID=8 or "
    L"EventID=10 or EventID=11 or EventID=12 or EventID=13 or EventID=14 or EventID=15 or EventID=22 or EventID=25 or "
    L"EventID=23 or EventID=26)]]";

bool renderEventXml(EVT_HANDLE event, QString &xml) {
    DWORD used = 0, properties = 0;
    if (EvtRender(nullptr, event, EvtRenderEventXml, 0, nullptr, &used, &properties))
        return false;
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || used == 0)
        return false;
    QVector<wchar_t> buffer(static_cast<qsizetype>(used / sizeof(wchar_t)) + 2);
    if (!EvtRender(nullptr, event, EvtRenderEventXml, used,
                   buffer.data(), &used, &properties))
        return false;
    xml = QString::fromWCharArray(buffer.constData());
    return true;
}


}

RuntimeMonitor::RuntimeMonitor(QObject *parent) : QThread(parent) {}

RuntimeMonitor::~RuntimeMonitor() {
    requestStop();
    wait(2500);
}

void RuntimeMonitor::startForProcess(quint32 rootPid) {
    requestStop();
    wait();
    rootPid_ = rootPid;
    sessionStartedAt_ = QDateTime::currentDateTimeUtc().addSecs(-5);
    trackedPids_.clear();
    livePids_.clear();
    seenRecordIds_.clear();
    lastRecordId_ = 0;
    sysmonUnavailableReported_ = false;
    stopRequested_.store(false);
    trackedPids_.insert(rootPid);
    livePids_.insert(rootPid);
    start();
}

void RuntimeMonitor::requestStop() {
    stopRequested_.store(true);
}

void RuntimeMonitor::terminateProcessTree() const {
    if (rootPid_ == 0) return;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    QHash<quint32, quint32> parents;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry)) {
        do {
            parents.insert(entry.th32ProcessID, entry.th32ParentProcessID);
        } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);

    QSet<quint32> tree{rootPid_};
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto it = parents.cbegin(); it != parents.cend(); ++it) {
            if (!tree.contains(it.key()) && tree.contains(it.value())) {
                tree.insert(it.key());
                changed = true;
            }
        }
    }
    for (quint32 pid : tree) {
        HANDLE process = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (process) {
            TerminateProcess(process, 1);
            CloseHandle(process);
        }
    }
}

bool RuntimeMonitor::isTracked(quint32 pid) const {
    return pid != 0 && trackedPids_.contains(pid);
}

void RuntimeMonitor::refreshProcessTree() {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    QVector<PROCESSENTRY32W> processes;
    if (Process32FirstW(snapshot, &entry)) {
        do { processes.push_back(entry); } while (Process32NextW(snapshot, &entry));
    }
    CloseHandle(snapshot);

    QSet<quint32> alive;
    for (const auto &process : processes) alive.insert(process.th32ProcessID);
    for (auto it = livePids_.begin(); it != livePids_.end();) {
        if (!alive.contains(*it)) it = livePids_.erase(it); else ++it;
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (const auto &process : processes) {
            const quint32 pid = process.th32ProcessID;
            const quint32 parent = process.th32ParentProcessID;
            if (!trackedPids_.contains(pid) && livePids_.contains(parent)) {
                trackedPids_.insert(pid);
                livePids_.insert(pid);
                changed = true;
            }
        }
    }
}

void RuntimeMonitor::pollSysmon() {
    EVT_HANDLE query = EvtQuery(nullptr, kSysmonChannel, kQuery,
                                EvtQueryChannelPath | EvtQueryReverseDirection);
    if (!query) {
        if (!sysmonUnavailableReported_) {
            sysmonUnavailableReported_ = true;
            emit monitorStatus(QStringLiteral(
                "Sysmon 日志不可用：请安装并配置 Sysmon；当前仅跟踪进程树，不会伪造文件/注册表事件。"));
        }
        return;
    }
    sysmonUnavailableReported_ = false;

    QVector<ParsedSysmonEvent> batch;
    EVT_HANDLE handles[64]{};
    DWORD returned = 0;
    DWORD fetched = 0;
    constexpr DWORD kMaxEventsPerPoll = 512;
    while (!stopRequested_.load() && fetched < kMaxEventsPerPoll) {
        if (!EvtNext(query, 64, handles, 0, 0, &returned)) {
            const DWORD error = GetLastError();
            if (error != ERROR_NO_MORE_ITEMS && error != ERROR_TIMEOUT) {
                emit monitorStatus(QStringLiteral("读取 Sysmon 事件失败，Windows 错误码：%1").arg(error));
            }
            break;
        }
        fetched += returned;
        for (DWORD i = 0; i < returned; ++i) {
            QString xml;
            if (renderEventXml(handles[i], xml)) {
                ParsedSysmonEvent parsed = SysmonEventParser::parse(xml);
                if (parsed.recordId > lastRecordId_) batch.push_back(std::move(parsed));
            }
            EvtClose(handles[i]);
        }
    }
    EvtClose(query);

    std::sort(batch.begin(), batch.end(), [](const ParsedSysmonEvent &a, const ParsedSysmonEvent &b) {
        return a.recordId < b.recordId;
    });

    for (const auto &item : batch) {
        lastRecordId_ = qMax(lastRecordId_, item.recordId);
        if (item.recordId == 0 || seenRecordIds_.contains(item.recordId)) continue;
        seenRecordIds_.insert(item.recordId);
        if (item.time.isValid() && item.time.toUTC() < sessionStartedAt_) continue;

        if (item.eventId == 1 && item.pid != 0 && isTracked(item.ppid)) {
            trackedPids_.insert(item.pid);
            livePids_.insert(item.pid);
        }

        quint32 eventPid = item.pid;
        if (!isTracked(eventPid) && (item.eventId == 8 || item.eventId == 10) && isTracked(item.targetPid))
            eventPid = item.targetPid;
        if (!isTracked(eventPid)) continue;
        RuntimeEvent event;
        event.time = item.time.isValid() ? item.time : QDateTime::currentDateTime();
        event.pid = eventPid;
        if ((item.eventId == 8 || item.eventId == 10) && eventPid == item.targetPid && eventPid != item.pid)
            event.processName = item.data.value(QStringLiteral("TargetImage"));
        if (event.processName.isEmpty()) event.processName = item.data.value(QStringLiteral("Image"));
        if (event.processName.isEmpty()) event.processName = item.data.value(QStringLiteral("SourceImage"));
        if (event.processName.isEmpty()) event.processName = item.data.value(QStringLiteral("ProcessName"));
        event.kind = SysmonEventParser::kind(item.eventId);
        event.detail = SysmonEventParser::detail(item);
        emit eventCaptured(event);
    }
    if (seenRecordIds_.size() > 20000) seenRecordIds_.clear();
}

void RuntimeMonitor::run() {
    emit monitorStatus(QStringLiteral("进程树跟踪已启动；Sysmon 事件采集正在初始化。"));
    while (!stopRequested_.load()) {
        refreshProcessTree();
        pollSysmon();
        if (livePids_.isEmpty()) {
            emit processTreeFinished();
            break;
        }
        for (int i = 0; i < 10 && !stopRequested_.load(); ++i)
            QThread::msleep(150);
    }
    emit monitorStatus(QStringLiteral("运行行为监控已停止。"));
}
