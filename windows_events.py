"""Optional Sysmon event-log reader for Windows.
Sysmon must be installed and configured. This supplements (does not replace) psutil sampling.
"""
import datetime
import subprocess
import xml.etree.ElementTree as ET

LOG_NAME = "Microsoft-Windows-Sysmon/Operational"
EVENT_KINDS = {
    1: "系统事件·进程创建", 3: "系统事件·网络连接",
    11: "系统事件·文件创建", 12: "系统事件·注册表创建/删除",
    13: "系统事件·注册表值修改", 14: "系统事件·注册表重命名",
    23: "系统事件·文件删除归档", 26: "系统事件·文件删除",
}
_seen_records = set()
_unavailable_reported = False

def _event_data(node):
    return {item.attrib.get("Name", ""): item.text or ""
            for item in node.findall(".//{*}EventData/{*}Data")}

def _pid(value):
    try: return int(value, 0)
    except (TypeError, ValueError):
        try: return int(value, 10)
        except (TypeError, ValueError): return 0

def parse_sysmon_xml(xml_text, tracked_pids):
    try: root = ET.fromstring("<Events>"+xml_text+"</Events>")
    except ET.ParseError: return []
    tracked = set(tracked_pids)
    rows = []
    for event in root.findall(".//{*}Event"):
        system = event.find("{*}System")
        if system is None: continue
        try:
            event_id = int(system.findtext("{*}EventID", "0"))
            record_id = int(system.findtext("{*}EventRecordID", "0"))
        except ValueError: continue
        if event_id not in EVENT_KINDS or record_id in _seen_records: continue
        data = _event_data(event)
        pid, ppid = _pid(data.get("ProcessId")), _pid(data.get("ParentProcessId"))
        if pid not in tracked and not (event_id == 1 and ppid in tracked): continue
        if event_id == 1 and pid: tracked.add(pid)
        keys = ("Image","ParentImage","TargetFilename","TargetObject","Details",
                "DestinationIp","DestinationPort","SourceIp","SourcePort",
                "Protocol","CommandLine","EventType")
        detail = " | ".join(k+"="+data[k] for k in keys if data.get(k))
        time_node = system.find("{*}TimeCreated")
        timestamp = time_node.attrib.get("SystemTime","") if time_node is not None else ""
        if timestamp:
            try: timestamp = datetime.datetime.fromisoformat(timestamp.replace("Z","+00:00")).astimezone().strftime("%Y-%m-%d %H:%M:%S")
            except ValueError: pass
        rows.append((timestamp or datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
                     pid, EVENT_KINDS[event_id], detail or "Sysmon EventID="+str(event_id)))
        _seen_records.add(record_id)
    if len(_seen_records) > 10000: _seen_records.clear()
    return rows

def poll_sysmon_events(tracked_pids):
    global _unavailable_reported
    if not tracked_pids: return []
    result = subprocess.run(["wevtutil","qe",LOG_NAME,"/f:xml","/rd:true","/c:300"],
        capture_output=True, text=True, encoding="utf-8", errors="replace",
        timeout=8, check=False)
    if result.returncode:
        if _unavailable_reported: return []
        _unavailable_reported = True
        raise RuntimeError((result.stderr or result.stdout or "Sysmon 日志不可用").strip()[:300])
    _unavailable_reported = False
    return parse_sysmon_xml(result.stdout, tracked_pids)
