#include "runtime_monitor.h"

#include <QHash>
#include <QXmlStreamReader>
#include <QVector>
#include <QThread>

#include <tlhelp32.h>
#include <winevt.h>

#include <algorithm>
#include <memory>
#include <QHash>
#include <QSet>

#pragma comment(lib, "wevtapi.lib")

namespace {
constexpr wchar_t kSysmonChannel[] = L"Microsoft-Windows-Sysmon/Operational";
constexpr wchar_t kQuery[] =
    L"*[System[(EventID=1 or EventID=2 or EventID=3 or EventID=5 or EventID=6 or EventID=7 or EventID=8 or "
    L"EventID=10 or EventID=11 or EventID=12 or EventID=13 or EventID=14 or EventID=15 or EventID=22 or EventID=25 or "
    L"EventID=23 or EventID=26)]]";

QString eventKind(quint32 id) {
    switch (id) {
    case 1: return QStringLiteral("进程创建");
    case 2: return QStringLiteral("文件创建时间修改");
    case 3: return QStringLiteral("网络连接");
    case 5: return QStringLiteral("进程终止");
    case 6: return QStringLiteral("驱动加载");
    case 7: return QStringLiteral("DLL/镜像加载");
    case 8: return QStringLiteral("远程线程创建");
    case 10: return QStringLiteral("进程访问");
    case 11: return QStringLiteral("文件创建");
    case 12: return QStringLiteral("注册表创建/删除");
    case 13: return QStringLiteral("注册表值修改");
    case 14: return QStringLiteral("注册表重命名");
    case 15: return QStringLiteral("文件流创建");
    case 22: return QStringLiteral("DNS 查询");
    case 25: return QStringLiteral("进程篡改检测");
    case 23: return QStringLiteral("文件删除归档");
    case 26: return QStringLiteral("文件删除");
    default: return QStringLiteral("Sysmon 事件 %1").arg(id);
    }
}

quint32 parsePid(const QString &value) {
    bool ok = false;
    quint64 parsed = value.trimmed().toULongLong(&ok, 0);
    if (!ok) parsed = value.trimmed().toULongLong(&ok, 10);
    return ok && parsed <= 0xffffffffULL ? static_cast<quint32>(parsed) : 0;
}

struct ParsedEvent {
    quint64 recordId = 0;
    quint32 eventId = 0;
    quint32 pid = 0;
    quint32 ppid = 0;
    quint32 targetPid = 0;
    QDateTime time;
    QHash<QString, QString> data;
};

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

ParsedEvent parseXml(const QString &xml) {
    ParsedEvent out;
    QXmlStreamReader reader(xml);
    bool inSystem = false;
    while (!reader.atEnd()) {
        reader.readNext();
        if (!reader.isStartElement()) continue;
        const QString name = reader.name().toString();
        if (name == QLatin1String("System")) inSystem = true;
        else if (name == QLatin1String("EventData")) inSystem = false;
        else if (inSystem && name == QLatin1String("EventID")) {
            out.eventId = reader.readElementText().toUInt();
        } else if (inSystem && name == QLatin1String("EventRecordID")) {
            out.recordId = reader.readElementText().toULongLong();
        } else if (inSystem && name == QLatin1String("TimeCreated")) {
            const QString stamp = reader.attributes().value(QLatin1String("SystemTime")).toString();
            out.time = QDateTime::fromString(stamp, Qt::ISODateWithMs);
            if (!out.time.isValid()) out.time = QDateTime::fromString(stamp, Qt::ISODate);
        } else if (name == QLatin1String("Data")) {
            const QString key = reader.attributes().value(QLatin1String("Name")).toString();
            const QString value = reader.readElementText(QXmlStreamReader::IncludeChildElements);
            if (!key.isEmpty()) out.data.insert(key, value);
        }
    }
    out.pid = parsePid(out.data.value(QStringLiteral("ProcessId")));
    if (out.pid == 0) out.pid = parsePid(out.data.value(QStringLiteral("SourceProcessId")));
    out.targetPid = parsePid(out.data.value(QStringLiteral("TargetProcessId")));
    out.ppid = parsePid(out.data.value(QStringLiteral("ParentProcessId")));
    return out;
}

QString makeDetail(const ParsedEvent &event) {
    static const QStringList keys = {
        QStringLiteral("Image"), QStringLiteral("ParentImage"),
        QStringLiteral("SourceImage"), QStringLiteral("TargetImage"),
        QStringLiteral("SourceProcessId"), QStringLiteral("TargetProcessId"),
        QStringLiteral("CommandLine"), QStringLiteral("ImageLoaded"),
        QStringLiteral("TargetImage"), QStringLiteral("TargetFilename"),
        QStringLiteral("TargetObject"), QStringLiteral("Details"),
        QStringLiteral("DestinationIp"), QStringLiteral("DestinationPort"),
        QStringLiteral("QueryName"), QStringLiteral("QueryResults"),
        QStringLiteral("SourceIp"), QStringLiteral("SourcePort"),
        QStringLiteral("Protocol"), QStringLiteral("EventType"),
        QStringLiteral("StartAddress"), QStringLiteral("GrantedAccess"),
        QStringLiteral("CallTrace"), QStringLiteral("Hashes"), QStringLiteral("Hash"),
        QStringLiteral("CreationUtcTime"), QStringLiteral("PreviousCreationUtcTime"),
        QStringLiteral("User")
    };
    QStringList fields;
    for (const auto &key : keys) {
        const QString value = event.data.value(key).trimmed();
        if (!value.isEmpty()) fields << key + QLatin1Char('=') + value;
    }
    if (fields.isEmpty()) fields << QStringLiteral("Sysmon EventID=%1").arg(event.eventId);
    return fields.join(QStringLiteral(" | "));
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

    QVector<ParsedEvent> batch;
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
                ParsedEvent parsed = parseXml(xml);
                if (parsed.recordId > lastRecordId_) batch.push_back(std::move(parsed));
            }
            EvtClose(handles[i]);
        }
    }
    EvtClose(query);

    std::sort(batch.begin(), batch.end(), [](const ParsedEvent &a, const ParsedEvent &b) {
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
        event.kind = eventKind(item.eventId);
        event.detail = makeDetail(item);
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
