#include "sysmon_event_parser.h"

#include <QXmlStreamReader>
#include <QStringList>

namespace {
quint32 parsePid(const QString &value) {
    const QString text = value.trimmed();
    bool ok = false;
    const bool hexadecimal = text.startsWith(QStringLiteral("0x"), Qt::CaseInsensitive);
    const quint64 parsed = text.toULongLong(&ok, hexadecimal ? 16 : 10);
    return ok && parsed <= 0xffffffffULL ? static_cast<quint32>(parsed) : 0;
}
}

ParsedSysmonEvent SysmonEventParser::parse(const QString &xml) {
    ParsedSysmonEvent out;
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

QString SysmonEventParser::kind(quint32 id) {
    switch (id) {
    case 1: return QStringLiteral("进程创建");
    case 2: return QStringLiteral("文件创建时间修改");
    case 3: return QStringLiteral("网络连接");
    case 5: return QStringLiteral("进程终止");
    case 7: return QStringLiteral("DLL/镜像加载");
    case 8: return QStringLiteral("远程线程创建");
    case 10: return QStringLiteral("进程访问");
    case 11: return QStringLiteral("文件创建");
    case 12: return QStringLiteral("注册表创建/删除");
    case 13: return QStringLiteral("注册表值修改");
    case 14: return QStringLiteral("注册表重命名");
    case 15: return QStringLiteral("文件流创建");
    case 22: return QStringLiteral("DNS 查询");
    case 23: return QStringLiteral("文件删除归档");
    case 25: return QStringLiteral("进程篡改检测");
    case 26: return QStringLiteral("文件删除");
    default: return QStringLiteral("Sysmon 事件 %1").arg(id);
    }
}

QString SysmonEventParser::detail(const ParsedSysmonEvent &event) {
    static const QStringList keys = {
        QStringLiteral("Image"), QStringLiteral("ParentImage"),
        QStringLiteral("SourceImage"), QStringLiteral("TargetImage"),
        QStringLiteral("SourceProcessId"), QStringLiteral("TargetProcessId"),
        QStringLiteral("CommandLine"), QStringLiteral("ParentCommandLine"), QStringLiteral("ImageLoaded"),\n        QStringLiteral("FileVersion"), QStringLiteral("Description"), QStringLiteral("Product"),\n        QStringLiteral("Company"), QStringLiteral("OriginalFileName"), QStringLiteral("Signed"),\n        QStringLiteral("Signature"), QStringLiteral("SignatureStatus"),
        QStringLiteral("TargetFilename"), QStringLiteral("TargetObject"),
        QStringLiteral("Details"), QStringLiteral("DestinationIp"),
        QStringLiteral("DestinationPort"), QStringLiteral("DestinationHostname"), QStringLiteral("Initiated"), QStringLiteral("SourceHostname"), QStringLiteral("QueryName"),
        QStringLiteral("QueryResults"), QStringLiteral("QueryStatus"), QStringLiteral("SourceIp"),
        QStringLiteral("SourcePort"), QStringLiteral("Protocol"),
        QStringLiteral("EventType"), QStringLiteral("StartAddress"),
        QStringLiteral("GrantedAccess"), QStringLiteral("CallTrace"), QStringLiteral("StartModule"), QStringLiteral("StartFunction"),
        QStringLiteral("Hashes"), QStringLiteral("Hash"),
        QStringLiteral("CreationUtcTime"), QStringLiteral("PreviousCreationUtcTime"),
        QStringLiteral("User"), QStringLiteral("IntegrityLevel"), QStringLiteral("LogonId"), QStringLiteral("LogonGuid"), QStringLiteral("UtcTime"), QStringLiteral("RuleName"), QStringLiteral("RuleNumber"), QStringLiteral("ParentProcessId"),
        QStringLiteral("ProcessGuid"), QStringLiteral("ParentProcessGuid")
    };
    QStringList parts;
    for (const QString &key : keys) {
        const QString value = event.data.value(key);
        if (!value.isEmpty()) parts << key + QStringLiteral("=") + value;
    }
    return parts.isEmpty() ? QStringLiteral("Sysmon EventID=%1").arg(event.eventId)
                           : parts.join(QStringLiteral(" | "));
}
